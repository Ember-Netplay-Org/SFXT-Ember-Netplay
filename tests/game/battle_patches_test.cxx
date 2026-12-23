// BattlePatches (src/game/battle/BattlePatches.hxx), R25 over a fake exe image: the projectile camera clamp's site found
// at install (without it the caller refuses netplay, battle/BattleStack), jumped over for a netplay battle and put back
// after it. No game; the four hooks are attached but never committed.

#include "game/battle/BattlePatches.hxx"
#include "game/battle/FloorPlacement.hxx"

#include <array>

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "FakeImage.hxx"
#include "test_support.hxx"

using namespace sfxt::game;
using sfxt_test::FakeImage;

namespace {

constexpr std::size_t kSuspendStateUpdate = 0x4000, kSiteAt = 0x10A, kJumpAt = 2;
// The clamp as both exes have it at SuspendState update +0x10A, absolute addresses filled in.
constexpr std::uint8_t kClamp[] = {0x85, 0xC0, 0x74, 0x42, 0xF3, 0x0F, 0x10, 0x90, 0xA0, 0x00, 0x00, 0x00, 0xA1, 0x10,
                                   0x20, 0x30, 0x40, 0xF3, 0x0F, 0x10, 0x00, 0xF3, 0x0F, 0x59, 0x05, 0x50, 0x60, 0x70,
                                   0x80, 0xF3, 0x0F, 0x10, 0x5C, 0x24, 0x14, 0x0F, 0x28, 0xCA, 0xF3, 0x0F, 0x5C, 0xC8,
                                   0x0F, 0x2F, 0xD9, 0x77, 0x06};
const short kAnyPrologue[] = {-1};

BattleAddresses TestTable() {
	BattleAddresses a;
	a.patches.itemActorCtor = Code{kPreferredBase + 0x3000, kAnyPrologue};
	a.patches.attackHolderCtor = Code{kPreferredBase + 0x3100, kAnyPrologue};
	a.patches.saveRequest = Code{kPreferredBase + 0x3200, kAnyPrologue};
	a.patches.matchSeed = Code{kPreferredBase + 0x3300, kAnyPrologue};
	a.patches.suspendStateUpdate = Code{kPreferredBase + kSuspendStateUpdate, kAnyPrologue};
	return a;
}

// The clamp's jump opcode: 0x74 (jz) as the game has it, 0xEB (jmp) while R25 is applied.
int Jump(const FakeImage& image) {
	return *image.At(kSuspendStateUpdate + kSiteAt + kJumpAt);
}

void WithoutTheClampSiteInstallSaysSo() {
	FakeImage image(0);
	BattlePatches patches;
	HookSet hooks;
	CHECK(!patches.InstallInto(hooks, TestTable(), image.At(0)));
}

void ANetplayBattleJumpsOverTheClampAndPutsItBack() {
	FakeImage image(0);
	std::memcpy(image.At(kSuspendStateUpdate + kSiteAt), kClamp, sizeof kClamp);
	BattlePatches patches;
	HookSet hooks;
	CHECK(patches.InstallInto(hooks, TestTable(), image.At(0)));
	CHECK_EQ(Jump(image), 0x74); // installing changes no code

	patches.BeginNetplayBattle();
	CHECK_EQ(Jump(image), 0xEB);
	const PatchesReport report = patches.EndNetplayBattle();
	CHECK(report.cameraPatched);
	CHECK_EQ(Jump(image), 0x74); // offline battles keep the game's clamp
}

void BytesChangedAfterInstallLeaveTheClampAlone() {
	FakeImage image(0);
	std::memcpy(image.At(kSuspendStateUpdate + kSiteAt), kClamp, sizeof kClamp);
	BattlePatches patches;
	HookSet hooks;
	CHECK(patches.InstallInto(hooks, TestTable(), image.At(0)));
	*image.At(kSuspendStateUpdate + kSiteAt + kJumpAt) = 0x75;
	patches.BeginNetplayBattle();
	CHECK_EQ(Jump(image), 0x75);
	CHECK(!patches.EndNetplayBattle().cameraPatched);
}

// The two actor positions at the same floor-demo checkpoint. Check both
// surrounding words, and leave an actor away from the origin untouched.
void FloorPlacement() {
	using Position = std::array<std::uint32_t, 3>;
	const auto settled = [](Position p) {
		std::array<unsigned char, sfxt::net::kActorTimersEnd> actor;
		actor.fill(0x5a);
		auto* at = actor.data() + sfxt::net::kActorTimersBegin;
		std::memcpy(at, p.data(), sizeof(p));
		floor_change::SettleOrigin(actor.data());
		CHECK_EQ(at[-1], 0x5a);
		CHECK_EQ(at[sizeof(p)], 0x5a);
		std::memcpy(p.data(), at, sizeof(p));
		return p;
	};
	CHECK(settled({0x35ff1759, 0, 0xb5ff037a}) == Position{});
	CHECK(settled({0x35ff0381, 0, 0xb5ff037f}) == Position{});
	for (Position p : {Position{0x35ff0381, 0, 0x3f000000}, Position{0x3fc00000, 0, 0},
	                   Position{0, 0x35000000, 0}, Position{0x36070000, 0, 0}})
		CHECK(settled(p) == p);
}

} // namespace

int main() {
	FloorPlacement();
	WithoutTheClampSiteInstallSaysSo();
	ANetplayBattleJumpsOverTheClampAndPutsItBack();
	BytesChangedAfterInstallLeaveTheClampAlone();
	std::puts("battle_patches_test: ok");
	return 0;
}
