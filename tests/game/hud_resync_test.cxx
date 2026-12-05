// HudResync (src/game/battle/HudResync.hxx): the undo count each of the HUD's undos is given (the engine's own outside a
// netplay battle, none inside one but in a load's rewind, the load's records there), the cockpit the lab reads (met in a
// rewind, dropped with its battle), then the two hooks over a fake exe image.

#include "game/battle/HudResync.hxx"

#include <array>
#include <string>

#include "FakeImage.hxx"
#include "test_support.hxx"

using namespace sfxt::game;
using sfxt_test::FakeImage;

namespace {

// The cockpit data: the point indices' cache at +8 (current and previous of side 0, then side 1).
struct Cockpit {
	std::array<std::uint32_t, 8> words{};
	std::uint8_t* data() { return reinterpret_cast<std::uint8_t*>(words.data()); }
	void Points(std::uint32_t side0, std::uint32_t side1) {
		words[2] = side0;
		words[4] = side1;
	}
};

void OutsideANetplayBattleTheEngineCounts() {
	HudResync hud;
	Cockpit cockpit;
	CHECK_EQ(hud.UndoCount(cockpit.data(), 7), 7);
	{
		const HudResync::Rewind rewind(hud, 3); // no battle: a rewind changes nothing
		CHECK_EQ(hud.UndoCount(cockpit.data(), 7), 7);
	}
	CHECK(!hud.PointIndices());
}

void InsideOneOnlyALoadsRewindUndoesAndByItsRecords() {
	HudResync hud;
	Cockpit cockpit;
	hud.BeginBattle();
	CHECK_EQ(hud.UndoCount(cockpit.data(), 7), 0); // the engine's count is never taken (R52)
	CHECK(!hud.PointIndices());                     // and the cockpit is not met outside a rewind
	{
		const HudResync::Rewind rewind(hud, 4);
		CHECK_EQ(hud.UndoCount(cockpit.data(), 1), 4); // the cockpit's history: the 4 records after the restored one
		CHECK_EQ(hud.UndoCount(nullptr, 1), 4);        // the bars' history: the same 4
	}
	CHECK_EQ(hud.UndoCount(cockpit.data(), 7), 0);
	cockpit.Points(1, 2);
	CHECK((hud.PointIndices() == std::array<std::uint32_t, 2>{1, 2}));
	cockpit.Points(0, 3); // a tag, a Cross Assault or a Pandora move: read as it is now
	CHECK((hud.PointIndices() == std::array<std::uint32_t, 2>{0, 3}));
	{
		const HudResync::Rewind rewind(hud, 0); // a load of the newest record: nothing after it
		CHECK_EQ(hud.UndoCount(cockpit.data(), 7), 0);
	}
}

void TheCockpitIsDroppedWithItsBattle() {
	HudResync hud;
	Cockpit first, next;
	hud.BeginBattle();
	{
		const HudResync::Rewind rewind(hud, 2);
		hud.UndoCount(first.data(), 0);
	}
	CHECK(hud.PointIndices().has_value());
	hud.EndBattle();
	CHECK(!hud.PointIndices()); // the battle's cockpit is freed with it (SFXT-15): never read again
	CHECK_EQ(hud.UndoCount(first.data(), 5), 5);
	hud.BeginBattle();
	CHECK(!hud.PointIndices());
	next.Points(1, 0);
	{
		const HudResync::Rewind rewind(hud, 1);
		hud.UndoCount(next.data(), 0);
	}
	CHECK((hud.PointIndices() == std::array<std::uint32_t, 2>{1, 0}));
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

std::uint32_t CallCancelSwaps(FakeImage& image, Cockpit& cockpit, int n) {
	reinterpret_cast<void(__stdcall*)(std::uint8_t*, int)>(image.At(0x3100))(cockpit.data(), n);
	return cockpit.words[0];
}
std::uint32_t CallCancelEvents(FakeImage& image, Cockpit& bars, int n) {
	reinterpret_cast<void(__fastcall*)(std::uint8_t*, void*, int)>(image.At(0x3200))(bars.data(), nullptr, n);
	return bars.words[0];
}

void TheHooksHandTheGameTheCount() {
	FakeImage image(0);
	PutStubs(image);
	Cockpit cockpit, bars;
	HudResync hud;
	HookSet hooks;
	hud.InstallInto(hooks, TestTable(), image.At(0));
	CHECK(hooks.Commit());

	CHECK_EQ(CallCancelSwaps(image, cockpit, 5), 5u); // no netplay battle: the game's own count
	CHECK_EQ(CallCancelEvents(image, bars, 6), 6u);
	hud.BeginBattle();
	CHECK_EQ(CallCancelSwaps(image, cockpit, 5), 0u);
	CHECK_EQ(CallCancelEvents(image, bars, 6), 0u);
	{
		const HudResync::Rewind rewind(hud, 3);
		CHECK_EQ(CallCancelSwaps(image, cockpit, 9), 3u);
		CHECK_EQ(CallCancelEvents(image, bars, 9), 3u);
	}
	cockpit.Points(1, 1);
	CHECK((hud.PointIndices() == std::array<std::uint32_t, 2>{1, 1})); // the cockpit the swaps' undo was given
	hud.EndBattle();
	CHECK_EQ(CallCancelSwaps(image, cockpit, 5), 5u);
}

void AWrongBuildIsRefusedBeforeAnythingIsHooked() {
	FakeImage image(0);
	PutStubs(image);
	image.Put(0x3200, {0x55, 0x8B, 0xEC, 0x90, 0x90}); // not the undo's prologue
	HudResync hud;
	HookSet hooks;
	hud.InstallInto(hooks, TestTable(), image.At(0));
	const HookResult result = hooks.Commit();
	CHECK(result.status == HookStatus::TargetMismatch);
	CHECK_EQ(result.hook, std::string("hud.cancelEvents"));
	Cockpit cockpit;
	hud.BeginBattle();
	CHECK_EQ(CallCancelSwaps(image, cockpit, 4), 4u); // nothing was hooked: the game's count reaches it
}

} // namespace

int main() {
	OutsideANetplayBattleTheEngineCounts();
	InsideOneOnlyALoadsRewindUndoesAndByItsRecords();
	TheCockpitIsDroppedWithItsBattle();
	TheHooksHandTheGameTheCount();
	AWrongBuildIsRefusedBeforeAnythingIsHooked();
	std::puts("hud_resync_test: ok");
	return 0;
}
