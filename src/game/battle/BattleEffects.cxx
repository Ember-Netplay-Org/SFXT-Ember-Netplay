#include "game/battle/BattleEffects.hxx"

#include <intrin.h>

#include <algorithm>
#include <cassert>
#include <cstring>
#include <utility>

#include "game/battle/EvaLocks.hxx"
#include "game/battle/PresentationActors.hxx"

namespace sfxt::game {
namespace {

// The vftable slots VfxReclaim answers for (EMBER_EFFECTS_ROLLBACK.md 8.d): the container's reclaim, the "VfxDelete"
// task, and the object's alive getter, which the reclaim asks.
constexpr std::size_t kReclaimSlot = 14, kAliveSlot = 15, kKillSlot = 11;

using ReclaimFn = int(__thiscall*)(void* container);
using AliveFn = int(__thiscall*)(void* actor);
using ActorUpdateFn = int(__thiscall*)(void* actor, float dt);

// The two guarded calls' trampolines. Their conventions are not needed: the shims below save every register, note the
// call and jump on, so they need a place an indirect jump can name (a detour has no context argument).
void* s_luaEffectCreate;
void* s_decorFxDeleter;

EffectsOff OffBecause(OpenError error) {
	switch (error) {
	case OpenError::WrongVftable: return EffectsOff::WrongVftable;
	case OpenError::PoolsNotMade: return EffectsOff::PoolsNotMade;
	case OpenError::PoolLayout: return EffectsOff::PoolLayout;
	case OpenError::FreeStackCorrupt: return EffectsOff::FreeStackCorrupt;
	}
	return EffectsOff::WrongVftable;
}

} // namespace

void __cdecl NoteStageEffect() {
	if (BattleEffects::s_owner) BattleEffects::s_owner->OnStageEffect();
}

namespace {

__declspec(naked) void LuaEffectCreateShim() {
	__asm {
		pushad
		pushfd
		call NoteStageEffect
		popfd
		popad
		jmp dword ptr [s_luaEffectCreate]
	}
}

__declspec(naked) void DecorFxDeleterShim() {
	__asm {
		pushad
		pushfd
		call NoteStageEffect
		popfd
		popad
		jmp dword ptr [s_decorFxDeleter]
	}
}

} // namespace

const char* Describe(EffectsOff why) {
	switch (why) {
	case EffectsOff::NotInstalled: return "the effect hooks are not installed";
	case EffectsOff::WrongVftable: return "the Eva manager is not the build's EmEffect";
	case EffectsOff::PoolsNotMade: return "the Eva pools are not made";
	case EffectsOff::PoolLayout: return "an Eva pool is not laid out as the game's";
	case EffectsOff::FreeStackCorrupt: return "an Eva pool's free stack is corrupt";
	}
	return "";
}

BattleEffects* BattleEffects::s_owner = nullptr;

BattleEffects::~BattleEffects() {
	if (s_owner == this) s_owner = nullptr;
}

void BattleEffects::InstallInto(HookSet& hooks, const BattleAddresses& a, const void* image) {
	assert(!s_owner && "BattleEffects: one owner per process");
	s_owner = this;
	build_ = EffectBuildFor(a, image);
	const auto& e = a.effects;
	auto slot = [image](Vtable v, std::size_t index) { return reinterpret_cast<void**>(Resolve(v.va, image)) + index; };
	auto detour = [](auto fn) { return reinterpret_cast<void*>(fn); };
	hooks.AttachSlot(slot(a.objects.vfxContainer, kReclaimSlot), detour(&ReclaimShim), &reclaim_original_, "effects.containerReclaim",
	                 Resolve(e.containerReclaim.va, image));
	hooks.AttachSlot(slot(a.objects.vfxActor, kAliveSlot), detour(&AliveShim), &alive_original_, "effects.actorAlive",
	                 Resolve(e.actorAlive.va, image));
	actorUpdate_ = Resolve(e.actorUpdate.va, image);
	hooks.Attach(&actorUpdate_, detour(&ActorUpdateShim), "effects.actorUpdate", e.actorUpdate.prologue);
	s_luaEffectCreate = Resolve(e.luaEffectCreate.va, image);
	hooks.Attach(&s_luaEffectCreate, detour(&LuaEffectCreateShim), "effects.luaEffectCreate", e.luaEffectCreate.prologue);
	s_decorFxDeleter = Resolve(e.decorFxDeleter.va, image);
	hooks.Attach(&s_decorFxDeleter, detour(&DecorFxDeleterShim), "effects.decorFxDeleter", e.decorFxDeleter.prologue);
}

std::optional<EffectsOff> BattleEffects::BeginBattle(GameMemory memory) {
	reclaim_.Clear();
	guardTripped_ = guardUnreported_ = false;
	if (!build_) return EffectsOff::NotInstalled;
	memory_ = memory;
	if (pools_) {
		pools_->Reset();
		return std::nullopt;
	}
	std::variant<EffectState, OpenError> opened = EffectState::Open(memory, *build_);
	if (const OpenError* error = std::get_if<OpenError>(&opened)) return OffBecause(*error);
	pools_.emplace(std::move(std::get<EffectState>(opened)));
	return std::nullopt;
}

EffectsReport BattleEffects::EndBattle() {
	EffectsReport report;
	if (pools_) report.pools = pools_->Stats();
	report.held = reclaim_.Held();
	report.reclaimOverflows = reclaim_.Overflows();
	report.killsRepeated = reclaim_.KillsRepeated();
	report.guardTripped = guardTripped_;
	reclaim_.Clear();
	return report;
}

BattleEffects::UpdateScope::UpdateScope(BattleEffects& effects, std::uint32_t frame, bool replaying, bool rewindable)
	: effects_(effects) {
	effects_.reclaim_.BeginUpdate(frame);
	effects_.updating_ = true;
	effects_.replaying_ = replaying;
	effects_.rewindable_ = rewindable;
}

BattleEffects::UpdateScope::~UpdateScope() {
	effects_.updating_ = effects_.replaying_ = effects_.rewindable_ = false;
}

SaveResult BattleEffects::Save(std::uint32_t frame) {
	if (!pools_) return SaveResult::Disabled;
	const EvaLockGuard lock(memory_, build_->evaManager);
	return pools_->Save(frame);
}

RestoreResult BattleEffects::Restore(std::uint32_t frame) {
	reclaim_.Restored(frame);
	if (!pools_) return RestoreResult::Disabled;
	const EvaLockGuard lock(memory_, build_->evaManager);
	return pools_->Restore(frame);
}

bool BattleEffects::TakeGuardTrip() {
	return std::exchange(guardUnreported_, false);
}

// A stage effect made or freed inside a frame a load may still go back before: no pool restore is safe for the rest of
// the battle (design 8.c: its DecorFx actor is in no memento, so a restore would free its effect under it or a replay
// make it twice). Outside a frame (stage load, battle teardown), and in frames no load can reach behind (the intro
// before the first fight frame, the stretch between rounds past a rollback's reach), it is the game's own business:
// every snapshot a load can still restore was taken after it. (First in-game light, 2026-12-03: the stage made one at
// frame 96 of the intro, which turned the pools off for every battle.)
void BattleEffects::OnStageEffect() {
	if (!updating_ || !rewindable_ || guardTripped_) return;
	guardTripped_ = guardUnreported_ = true;
	if (pools_) pools_->DisableForBattle();
}

// A Vfx object's kill (Vfx::Impl::Actor slot 11 with 0, as the reclaim calls it: the actor reset, its effect released).
static void KillVfxObject(VfxObject object) {
	using Kill = void(__thiscall*)(void* actor, int how);
	void* actor = reinterpret_cast<void*>(object);
	reinterpret_cast<Kill>((*static_cast<void***>(actor))[kKillSlot])(actor, 0);
}

// The game's reclaim; inside a frame, the alive getter answers for VfxReclaim while it runs (and first, the kills a
// restore made owed for this update).
int __fastcall BattleEffects::ReclaimShim(void* container, void*) {
	BattleEffects& self = *s_owner;
	// An owed kill applies only to the dead object the first play killed: its slot may hold a new, live spawn by now.
	if (self.updating_)
		self.reclaim_.TakeOwedKills([&self](VfxObject object) {
			if (!reinterpret_cast<AliveFn>(self.alive_original_)(reinterpret_cast<void*>(object))) KillVfxObject(object);
		});
	else ++self.reclaimsOutside_;
	self.reclaiming_ = self.updating_;
	const int result = reinterpret_cast<ReclaimFn>(self.reclaim_original_)(container);
	self.reclaiming_ = false;
	return result;
}

int __fastcall BattleEffects::AliveShim(void* actor, void*) {
	BattleEffects& self = *s_owner;
	const int alive = reinterpret_cast<AliveFn>(self.alive_original_)(actor);
	if (!self.reclaiming_) {
		if (!alive) {
			++self.deadOutside_;
			self.NoteDeadCaller(reinterpret_cast<std::uintptr_t>(_ReturnAddress()));
		}
		return alive;
	}
	return self.reclaim_.KeepAlive(reinterpret_cast<VfxObject>(actor), alive != 0) ? 1 : 0;
}

void BattleEffects::NoteDeadCaller(std::uintptr_t returnAddress) {
	const auto end = deadCallers_.begin() + static_cast<std::ptrdiff_t>(deadCallerCount_);
	const bool known = std::any_of(deadCallers_.begin(), end, [&](const DeadCaller& c) {
		return c.returnAddress == returnAddress && c.inUpdate == updating_;
	});
	if (!known && deadCallerCount_ < deadCallers_.size()) deadCallers_[deadCallerCount_++] = {returnAddress, updating_};
}

// A replayed frame skips the pure decor models (PresentationActors); every other actor updates as the game has it.
int __fastcall BattleEffects::ActorUpdateShim(void* actor, void*, float dt) {
	BattleEffects& self = *s_owner;
	if (self.replaying_) {
		GameAddress vftable;
		std::memcpy(&vftable, actor, sizeof vftable);
		if (RoleOf(vftable, *self.build_) == ResimRole::LiveFramesOnly) return 0;
	}
	return reinterpret_cast<ActorUpdateFn>(self.actorUpdate_)(actor, dt);
}

} // namespace sfxt::game
