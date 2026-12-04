#include "game/battle/BattlePatches.hxx"

#include <cassert>
#include <cstring>
#include <span>
#include <utility>

namespace sfxt::game {
namespace {

// R22: the item constructor's last field is at 0x1BC; the smallest item object is 0x1D0.
constexpr std::size_t kItemZeroed = 0x1C0;

// C5: the attack holder's flags word and what its resets (vf1, vf3) write there (BattleAddresses.inc attackHolderCtor).
constexpr std::size_t kAttackFlags = 0x98;
constexpr std::uint32_t kAttackFlagsReset = 0xC000;

// R25: in Projectile::Detail::SuspendState's update, `test eax, eax; jz skip` after the view struct is fetched, then the
// view's x (+0xA0) against twice a screen constant. `jz` (0x74) becomes `jmp` (0xEB). The absolute addresses are
// wildcards. Found inside the function (at +0x10A in both exes), never elsewhere.
constexpr short kCameraPattern[] = {0x85, 0xC0, 0x74, 0x42, 0xF3, 0x0F, 0x10, 0x90, 0xA0, 0x00, 0x00, 0x00, 0xA1, -1, -1, -1,
                                    -1,   0xF3, 0x0F, 0x10, 0x00, 0xF3, 0x0F, 0x59, 0x05, -1,   -1,   -1,   -1,   0xF3, 0x0F, 0x10,
                                    0x5C, 0x24, 0x14, 0x0F, 0x28, 0xCA, 0xF3, 0x0F, 0x5C, 0xC8, 0x0F, 0x2F, 0xD9, 0x77, 0x06};
constexpr std::uint8_t kCameraJump[] = {0xEB};
constexpr std::size_t kCameraJumpAt = 2, kCameraWindow = 0x200;

// R19: MatchStart seeds each fighter's EmRandom with X+0x70 plus its index, X (the Setting) from (director +0x4C)->slot 0
// (an out shared_ptr; its one reference is kept, as the sidecar did).
constexpr std::size_t kSeedHolder = 0x4C, kSeedBase = 0x70;

using ItemCtorFn = void*(__stdcall*)(void* item);
using AttackHolderCtorFn = void*(__stdcall*)(void* holder);
using SaveRequestFn = int(__fastcall*)(void* impl, void* edx, char flag);
using MatchSeedFn = void(__stdcall*)(std::uint8_t* director);
using HolderSlot0 = void(__thiscall*)(std::uint8_t* holder, std::uint8_t** out);

} // namespace

BattlePatches* BattlePatches::s_owner = nullptr;

BattlePatches::BattlePatches() = default;

BattlePatches::~BattlePatches() {
	if (camera_ && camera_->IsApplied()) camera_->Revert();
	if (s_owner == this) s_owner = nullptr;
}

bool BattlePatches::InstallInto(HookSet& hooks, const BattleAddresses& a, const void* image) {
	assert(!s_owner && "BattlePatches: one owner per process");
	s_owner = this;
	const auto& p = a.patches;
	itemActorCtor_ = Resolve(p.itemActorCtor.va, image);
	attackHolderCtor_ = Resolve(p.attackHolderCtor.va, image);
	saveRequest_ = Resolve(p.saveRequest.va, image);
	matchSeed_ = Resolve(p.matchSeed.va, image);
	auto detour = [](auto fn) { return reinterpret_cast<void*>(fn); };
	hooks.Attach(&itemActorCtor_, detour(&ItemActorCtorDetour), "patches.itemActorCtor", p.itemActorCtor.prologue);
	hooks.Attach(&attackHolderCtor_, detour(&AttackHolderCtorDetour), "patches.attackHolderCtor", p.attackHolderCtor.prologue);
	hooks.Attach(&saveRequest_, detour(&SaveRequestDetour), "patches.saveRequest", p.saveRequest.prologue);
	hooks.Attach(&matchSeed_, detour(&MatchSeedDetour), "patches.matchSeed", p.matchSeed.prologue);
	camera_.emplace("patches.projectileCamera", kCameraPattern, kCameraJumpAt, kCameraJump);
	const std::span<std::uint8_t> window(Resolve(p.suspendStateUpdate.va, image), kCameraWindow);
	return camera_->Find(window) == CodePatch::Found::Found;
}

void BattlePatches::BeginNetplayBattle() {
	report_ = {};
	netplay_ = Netplay{};
	report_.cameraPatched = camera_ && camera_->Apply() == CodePatch::Applied::Ok;
}

void BattlePatches::ResultFinal() {
	if (netplay_) netplay_->resultFinal = true;
	StartHeldSave();
}

PatchesReport BattlePatches::EndNetplayBattle() {
	if (camera_ && camera_->IsApplied()) camera_->Revert();
	netplay_.reset();
	StartHeldSave();
	return std::exchange(report_, {});
}

void BattlePatches::StartHeldSave() {
	if (const std::optional<HeldSave> save = std::exchange(held_, std::nullopt))
		reinterpret_cast<SaveRequestFn>(saveRequest_)(save->impl, nullptr, save->flag);
}

void* __stdcall BattlePatches::ItemActorCtorDetour(void* item) {
	BattlePatches& self = *s_owner;
	std::memset(item, 0, kItemZeroed);
	if (self.netplay_) ++self.report_.itemsZeroed;
	return reinterpret_cast<ItemCtorFn>(self.itemActorCtor_)(item);
}

void* __stdcall BattlePatches::AttackHolderCtorDetour(void* holder) {
	void* made = reinterpret_cast<AttackHolderCtorFn>(s_owner->attackHolderCtor_)(holder);
	std::memcpy(static_cast<std::uint8_t*>(holder) + kAttackFlags, &kAttackFlagsReset, sizeof kAttackFlagsReset);
	return made;
}

// The game's SaveDataControllerImplWin32 slot 6 (thiscall impl, flag): held while the result is open. Only the last
// request is kept: the game asks once per battle end.
int __fastcall BattlePatches::SaveRequestDetour(void* impl, void* edx, char flag) {
	BattlePatches& self = *s_owner;
	if (!self.netplay_ || self.netplay_->resultFinal) return reinterpret_cast<SaveRequestFn>(self.saveRequest_)(impl, edx, flag);
	self.held_ = HeldSave{impl, flag};
	self.report_.saveHeld = true;
	return 0;
}

void __stdcall BattlePatches::MatchSeedDetour(std::uint8_t* director) {
	BattlePatches& self = *s_owner;
	if (std::uint8_t* holder = self.netplay_ ? *reinterpret_cast<std::uint8_t**>(director + kSeedHolder) : nullptr) {
		std::uint8_t* base[2] = {};
		reinterpret_cast<HolderSlot0>((*reinterpret_cast<void***>(holder))[0])(holder, base);
		if (base[0]) {
			std::uint32_t seedBase = 0;
			std::memcpy(&seedBase, base[0] + kSeedBase, sizeof seedBase);
			self.report_.seedBase = seedBase;
		}
	}
	reinterpret_cast<MatchSeedFn>(self.matchSeed_)(director);
	if (self.matchStarted_) self.matchStarted_();
}

} // namespace sfxt::game
