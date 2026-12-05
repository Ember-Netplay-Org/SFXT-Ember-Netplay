// HudUndo (src/game/battle/HudUndo.hxx): the count each of the HUD's undos is given (the engine's own outside a netplay
// battle; inside one a load's records during its rewind, else none), then the two hooks over a fake exe image.

#include "game/battle/HudUndo.hxx"

#include <array>
#include <string>

#include "FakeImage.hxx"
#include "test_support.hxx"

using namespace sfxt::game;
using sfxt_test::FakeImage;

namespace {

void OutsideANetplayBattleTheEngineCounts() {
	HudUndo hud;
	CHECK_EQ(hud.UndoCount(7), 7);
	{
		const HudUndo::Rewind rewind(hud, 3); // no battle: a rewind changes nothing
		CHECK_EQ(hud.UndoCount(7), 7);
	}
	CHECK_EQ(hud.UndoCount(7), 7);
}

void InsideOneOnlyALoadsRewindUndoesAndByItsRecords() {
	HudUndo hud;
	hud.BeginBattle();
	CHECK_EQ(hud.UndoCount(7), 0); // the engine's count is never taken (R52)
	{
		const HudUndo::Rewind rewind(hud, 4);
		CHECK_EQ(hud.UndoCount(1), 4); // the 4 records after the restored one, for the cockpit's history and the bars'
		CHECK_EQ(hud.UndoCount(1), 4);
	}
	CHECK_EQ(hud.UndoCount(7), 0);
	{
		const HudUndo::Rewind rewind(hud, 0); // a load of the newest record: nothing after it
		CHECK_EQ(hud.UndoCount(7), 0);
	}
	hud.EndBattle();
	CHECK_EQ(hud.UndoCount(5), 5);
	hud.BeginBattle();
	CHECK_EQ(hud.UndoCount(5), 0);
	hud.EndBattle();
}

// Stubs for the hooked undos (stdcall data, n / fastcall data, edx, n): each stores n in data[0].
void PutStubs(FakeImage& image) {
	image.Put(0x3100, {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x0C, 0x8B, 0x4D, 0x08, 0x89, 0x01, 0x5D, 0xC2, 0x08, 0x00});
	image.Put(0x3200, {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x89, 0x01, 0x5D, 0xC2, 0x04, 0x00});
}

const short kCancelPrologue[] = {0x55, 0x8B, 0xEC, 0x8B, 0x45};

BattleAddresses TestTable() {
	BattleAddresses a;
	a.hud.cancelSwaps = Code{kPreferredBase + 0x3100, kCancelPrologue};
	a.hud.cancelEvents = Code{kPreferredBase + 0x3200, kCancelPrologue};
	return a;
}

std::uint32_t CallCancelSwaps(FakeImage& image, int n) {
	std::array<std::uint32_t, 4> cockpit{};
	reinterpret_cast<void(__stdcall*)(void*, int)>(image.At(0x3100))(cockpit.data(), n);
	return cockpit[0];
}
std::uint32_t CallCancelEvents(FakeImage& image, int n) {
	std::array<std::uint32_t, 4> bars{};
	reinterpret_cast<void(__fastcall*)(void*, void*, int)>(image.At(0x3200))(bars.data(), nullptr, n);
	return bars[0];
}

void TheHooksHandTheGameTheCount() {
	FakeImage image(0);
	PutStubs(image);
	HudUndo hud;
	HookSet hooks;
	hud.InstallInto(hooks, TestTable(), image.At(0));
	CHECK(hooks.Commit());

	CHECK_EQ(CallCancelSwaps(image, 5), 5u); // no netplay battle: the game's own count
	CHECK_EQ(CallCancelEvents(image, 6), 6u);
	hud.BeginBattle();
	CHECK_EQ(CallCancelSwaps(image, 5), 0u);
	CHECK_EQ(CallCancelEvents(image, 6), 0u);
	{
		const HudUndo::Rewind rewind(hud, 3);
		CHECK_EQ(CallCancelSwaps(image, 9), 3u);
		CHECK_EQ(CallCancelEvents(image, 9), 3u);
	}
	hud.EndBattle();
	CHECK_EQ(CallCancelSwaps(image, 5), 5u);
}

void AWrongBuildIsRefusedBeforeAnythingIsHooked() {
	FakeImage image(0);
	PutStubs(image);
	image.Put(0x3200, {0x55, 0x8B, 0xEC, 0x90, 0x90}); // not the undo's prologue
	HudUndo hud;
	HookSet hooks;
	hud.InstallInto(hooks, TestTable(), image.At(0));
	const HookResult result = hooks.Commit();
	CHECK(result.status == HookStatus::TargetMismatch);
	CHECK_EQ(result.hook, std::string("hud.cancelEvents"));
	hud.BeginBattle();
	CHECK_EQ(CallCancelSwaps(image, 4), 4u); // nothing was hooked: the game's count reaches it
}

} // namespace

int main() {
	OutsideANetplayBattleTheEngineCounts();
	InsideOneOnlyALoadsRewindUndoesAndByItsRecords();
	TheHooksHandTheGameTheCount();
	AWrongBuildIsRefusedBeforeAnythingIsHooked();
	std::puts("hud_undo_test: ok");
	return 0;
}
