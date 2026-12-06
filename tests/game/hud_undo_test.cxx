// HudUndo (src/game/battle/HudUndo.hxx): the count each of the HUD's undos is given (the engine's own outside a netplay
// battle; inside one, during a load's rewind, the entries recorded after the newest save of the loaded frame, else
// none), then the two hooks over a fake exe image.

#include "game/battle/HudUndo.hxx"

#include <array>
#include <string>

#include "FakeImage.hxx"
#include "test_support.hxx"

using namespace sfxt::game;
using sfxt_test::FakeImage;

namespace {

void SaveFrames(HudUndo& hud, int first, int last) {
	for (int frame = first; frame <= last; ++frame) hud.Saved(frame);
}

void OutsideANetplayBattleTheEngineCounts() {
	HudUndo hud;
	CHECK_EQ(hud.UndoCount(7), 7);
	SaveFrames(hud, 1, 4);
	{
		const HudUndo::Rewind rewind(hud, 1); // no battle: a rewind changes nothing
		CHECK_EQ(hud.UndoCount(7), 7);
	}
	CHECK_EQ(hud.UndoCount(7), 7);
}

void InsideOneOnlyALoadsRewindUndoesAndByTheEntriesAfterItsSave() {
	HudUndo hud;
	hud.BeginBattle();
	CHECK_EQ(hud.UndoCount(7), 0); // the engine's count is never taken (R52)
	SaveFrames(hud, 10, 14);
	{
		const HudUndo::Rewind rewind(hud, 10);
		CHECK_EQ(hud.UndoCount(1), 4); // the 4 saves after frame 10's, for the cockpit's history and the bars'
		CHECK_EQ(hud.UndoCount(1), 4);
	}
	CHECK_EQ(hud.UndoCount(7), 0);
	hud.Saved(11);
	{
		const HudUndo::Rewind rewind(hud, 11); // a load of the newest save: nothing after it
		CHECK_EQ(hud.UndoCount(7), 0);
	}
	hud.EndBattle();
	CHECK_EQ(hud.UndoCount(5), 5);
	hud.BeginBattle(); // a new battle holds no save of the last one
	hud.Saved(3);
	{
		const HudUndo::Rewind rewind(hud, 3);
		CHECK_EQ(hud.UndoCount(5), 0);
	}
	hud.EndBattle();
}

// The sync test's sequence that lost a Cross Assault start (2026-12-05, seed 12): frame 1856 saved, a load of 1848 drops
// it, the replay saves 1848 again and 1856 anew, and a later load takes 1856 from the dropped save's slot. Its state is
// the newest save's, so only the entries after that save are undone: one more would undo the start recorded with it,
// which no replay plays again.
void AnOlderSaveOfTheLoadedFrameUndoesOnlyWhatFollowsTheNewest() {
	HudUndo hud;
	hud.BeginBattle();
	SaveFrames(hud, 1848, 1856);
	{
		const HudUndo::Rewind rewind(hud, 1848);
		CHECK_EQ(hud.UndoCount(0), 8);
	}
	SaveFrames(hud, 1848, 1864); // the loaded frame saved again, then the replay and the frames after it
	{
		const HudUndo::Rewind rewind(hud, 1856);
		CHECK_EQ(hud.UndoCount(0), 8); // 1857 to 1864
	}
	{
		const HudUndo::Rewind rewind(hud, 1848);
		CHECK_EQ(hud.UndoCount(0), 8); // after the newest of its two saves: 1849 to 1856
	}
	hud.EndBattle();
}

void ALongTimelineKeepsItsNewestSaves() {
	HudUndo hud;
	hud.BeginBattle();
	SaveFrames(hud, 0, 99);
	{
		const HudUndo::Rewind rewind(hud, 70);
		CHECK_EQ(hud.UndoCount(0), 29);
	}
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
	SaveFrames(hud, 1, 4);
	{
		const HudUndo::Rewind rewind(hud, 1);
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
	InsideOneOnlyALoadsRewindUndoesAndByTheEntriesAfterItsSave();
	AnOlderSaveOfTheLoadedFrameUndoesOnlyWhatFollowsTheNewest();
	ALongTimelineKeepsItsNewestSaves();
	TheHooksHandTheGameTheCount();
	AWrongBuildIsRefusedBeforeAnythingIsHooked();
	std::puts("hud_undo_test: ok");
	return 0;
}
