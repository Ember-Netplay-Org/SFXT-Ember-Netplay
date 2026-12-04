// HudResync (src/game/battle/HudResync.hxx): the policy on a fake cockpit and a fake engine (a tag that is rolled back
// restores the shown side, a tag that appears only after a rollback is shown once, no change means no engine call, a
// replay never touches what is shown), then the three hooks over a fake exe image.

#include "game/battle/HudResync.hxx"

#include <array>
#include <vector>

#include "FakeImage.hxx"
#include "test_support.hxx"

using namespace sfxt::game;
using sfxt_test::FakeImage;

namespace {

// The cockpit's cache is at +8 of its data: cur and prev of side 0, then side 1.
struct Cockpit {
	std::array<std::uint32_t, 8> words{};
	Cockpit() { cache()[2] = cache()[3] = 1; } // point index 0 on side 0, 1 on side 1, no previous swap
	std::uint8_t* data() { return reinterpret_cast<std::uint8_t*>(words.data()); }
	std::uint32_t* cache() { return words.data() + 2; }
	std::array<std::uint32_t, 4> Cache() { return {cache()[0], cache()[1], cache()[2], cache()[3]}; }
};

struct ShowCall {
	int side;
	std::uint32_t from, to;
};

// What the game's swap does to the cache, recorded; the announcer's calls recorded as the id played, -1 for a clear.
struct FakeEngine : HudEngine {
	Cockpit* cockpit = nullptr;
	std::vector<ShowCall> calls;
	std::vector<int> announcer;
	void Show(std::uint8_t*, int side, std::uint32_t from, std::uint32_t to) override {
		calls.push_back({side, from, to});
		cockpit->cache()[2 * side + 1] = from;
		cockpit->cache()[2 * side] = to;
	}
	void Announce(void*, int id) override { announcer.push_back(id); }
	void ClearAnnouncer(void*) override { announcer.push_back(-1); }
};

struct Rig {
	Cockpit cockpit;
	FakeEngine engine;
	HudResync hud{engine};
	Rig() {
		engine.cockpit = &cockpit;
		hud.BeginBattle();
	}
	// The simulation's tag, through the hook: the game's own swap runs when the hook lets it.
	void Tag(int side, std::uint32_t index) {
		if (hud.OnChange(cockpit.data(), side, index) == HudChange::RunGame) {
			cockpit.cache()[2 * side + 1] = cockpit.cache()[2 * side];
			cockpit.cache()[2 * side] = index;
		}
	}
	// The round flow's request, through the hook: what the movie was asked to play.
	int announcerActor = 0;
	std::vector<int> movie;
	void Announce(int id) {
		if (hud.OnAnnounce(&announcerActor, id) == HudChange::RunGame) movie.push_back(id);
	}
};

constexpr int kRoundCall = 0, kKnockOut = 2, kTimeOver = 3;

void AReplayAcrossTheKnockOutLeavesTheBannerPlaying() {
	Rig r;
	r.Announce(kRoundCall);       // the round's start, before any rollback can reach
	r.hud.Save(0);                // the frame before the K.O.
	r.Announce(kKnockOut);        // live: the banner starts
	r.hud.Save(1);
	r.hud.Restore(0);             // a rollback behind the K.O.: its replay asks again
	r.hud.SetReplaying(true);
	r.Announce(kKnockOut);
	r.hud.SetReplaying(false);
	r.hud.AfterFrame();
	CHECK((r.movie == std::vector<int>{kRoundCall, kKnockOut})); // the banner was never started over
	CHECK(r.engine.announcer.empty());
	CHECK_EQ(r.hud.Announcer().played, 2u);
	CHECK_EQ(r.hud.Announcer().absorbed, 1u);
	r.hud.Restore(1);             // a rollback after it: nothing asks, nothing to do
	r.hud.AfterFrame();
	CHECK(r.engine.announcer.empty());
}

void AKnockOutTheRollbackTookBackClearsTheBanner() {
	Rig r;
	r.Announce(kRoundCall);
	r.hud.Save(0);
	r.Announce(kKnockOut);        // a K.O. on a predicted input
	r.hud.Restore(0);
	r.hud.SetReplaying(true);     // the real input: no K.O.
	r.hud.SetReplaying(false);
	r.hud.AfterFrame();
	CHECK((r.engine.announcer == std::vector<int>{-1}));
	CHECK_EQ(r.hud.Announcer().cleared, 1u);
	r.hud.AfterFrame();
	CHECK_EQ(r.engine.announcer.size(), std::size_t(1));
}

void AnAnnouncementFirstMetInAReplayPlaysOnceAfterIt() {
	Rig r;
	r.Announce(kRoundCall);
	r.hud.Save(0);
	r.hud.Restore(0);
	r.hud.SetReplaying(true);
	r.Announce(kKnockOut);        // the K.O. the live frames' prediction missed
	r.hud.SetReplaying(false);
	CHECK(r.engine.announcer.empty()); // nothing inside the replay
	r.hud.AfterFrame();
	CHECK((r.engine.announcer == std::vector<int>{kKnockOut}));
	r.hud.Save(1);
	r.Announce(kTimeOver);        // live again
	r.hud.Restore(1);
	r.hud.SetReplaying(true);
	r.Announce(kKnockOut);        // the same count, another announcement in its place
	r.hud.SetReplaying(false);
	r.hud.AfterFrame();
	CHECK((r.engine.announcer == std::vector<int>{kKnockOut, kKnockOut}));
	CHECK_EQ(r.hud.Announcer().late, 2u);
}

void OnlyTheFollowedAnnouncerInANetplayBattleIsAbsorbed() {
	FakeEngine engine;
	HudResync hud(engine);
	int mine = 0, other = 0;
	hud.SetReplaying(true);
	CHECK(hud.OnAnnounce(&mine, kKnockOut) == HudChange::RunGame); // no netplay battle
	hud.BeginBattle();
	CHECK(hud.OnAnnounce(&mine, kRoundCall) == HudChange::Absorb);
	CHECK(hud.OnAnnounce(&other, kKnockOut) == HudChange::RunGame);
	hud.Save(0);
	hud.EndBattle();
	hud.Restore(0);
	hud.AfterFrame();             // the battle's announcer is gone with it
	CHECK(engine.announcer.empty());
}

void ATagThatIsRolledBackRestoresTheShownSide() {
	Rig r;
	r.hud.Save(0);                // no tag yet: nothing to follow, the slot stays empty
	r.Tag(0, 1);                  // live: the bars swap now
	r.hud.Save(1);                // the cache holds the tag
	r.Tag(0, 0);                  // live: tagged back
	r.hud.AfterFrame();
	CHECK(r.engine.calls.empty()); // the game's own swaps keep bars and cache together
	r.hud.Restore(1);             // a rollback to the frame of the first tag; the frames after it replay without the second
	r.hud.AfterFrame();
	CHECK_EQ(r.engine.calls.size(), std::size_t(1));
	CHECK_EQ(r.engine.calls[0].side, 0);
	CHECK_EQ(r.engine.calls[0].from, 0u); // what the bars showed
	CHECK_EQ(r.engine.calls[0].to, 1u);   // what the restored simulation has
	CHECK((r.cockpit.Cache() == std::array<std::uint32_t, 4>{1, 0, 1, 1}));
	r.hud.Restore(0);             // an empty slot: the cache before the battle's first tag
	r.hud.AfterFrame();
	CHECK_EQ(r.engine.calls.size(), std::size_t(2));
	CHECK_EQ(r.engine.calls[1].to, 0u);
	CHECK((r.cockpit.Cache() == std::array<std::uint32_t, 4>{0, 1, 1, 1}));
}

void ATagThatAppearsOnlyAfterARollbackIsShownOnce() {
	Rig r;
	r.Tag(0, 1);
	r.hud.Save(3);                // the frame the rollback goes back to: bars on index 1 for side 0
	r.hud.Restore(3);
	r.hud.SetReplaying(true);
	r.Tag(1, 5);                  // the peer's input brought a tag the live frames did not have
	r.hud.SetReplaying(false);
	CHECK((r.cockpit.Cache() == std::array<std::uint32_t, 4>{1, 0, 5, 1}));
	CHECK(r.engine.calls.empty()); // the replay did not touch the bars
	r.hud.AfterFrame();
	CHECK_EQ(r.engine.calls.size(), std::size_t(1));
	CHECK_EQ(r.engine.calls[0].side, 1);
	CHECK_EQ(r.engine.calls[0].from, 1u);
	CHECK_EQ(r.engine.calls[0].to, 5u);
	r.hud.AfterFrame();           // and not again
	CHECK_EQ(r.engine.calls.size(), std::size_t(1));
}

void NoChangeMeansNoEngineCall() {
	Rig r;
	r.Tag(0, 1);
	r.hud.Save(2);
	r.hud.Restore(2);             // a rollback to a frame whose cache equals the bars
	r.hud.AfterFrame();
	r.hud.AfterFrame();
	CHECK(r.engine.calls.empty());
}

void AReplayNeverTouchesTheShownState() {
	Rig r;
	r.Tag(0, 1);
	r.hud.Save(2);
	r.hud.Restore(2);
	r.hud.SetReplaying(true);
	r.Tag(0, 0);
	r.Tag(0, 1);
	r.hud.SetReplaying(false);
	r.hud.AfterFrame();           // the replay ended where it began: the bars were never moved
	CHECK(r.engine.calls.empty());
	r.hud.SetReplaying(true);
	r.Tag(0, 0);
	r.hud.SetReplaying(false);
	r.hud.Restore(2);             // another rollback before AfterFrame
	r.hud.AfterFrame();
	CHECK(r.engine.calls.empty());
}

void OnlyTheFollowedCockpitInANetplayBattleIsAbsorbed() {
	Cockpit mine, other;
	FakeEngine engine;
	HudResync hud(engine);
	hud.SetReplaying(true);
	CHECK(hud.OnChange(other.data(), 0, 1) == HudChange::RunGame); // no netplay battle: the game's alone
	hud.BeginBattle();
	CHECK(hud.OnChange(mine.data(), 0, 1) == HudChange::Absorb);   // adopted, and it is a replay
	CHECK(hud.OnChange(other.data(), 0, 2) == HudChange::RunGame); // another cockpit
	CHECK(hud.OnChange(mine.data(), 7, 1) == HudChange::RunGame);  // a side the bars do not have
	hud.SetReplaying(false);
	CHECK(hud.OnChange(mine.data(), 1, 3) == HudChange::RunGame);
	hud.Save(0);
	hud.EndBattle();
	const std::array<std::uint32_t, 8> gone = mine.words; // the battle's cockpit is freed with it (SFXT-15): never touched again
	hud.Restore(0);
	hud.AfterFrame();             // nothing is followed any more
	CHECK(engine.calls.empty());
	CHECK(hud.OnChange(mine.data(), 0, 1) == HudChange::RunGame);
	mine.words = gone;            // the game's own swap above wrote it, as the game does outside a netplay battle
	hud.BeginBattle();            // the next battle adopts its own
	hud.Restore(0);               // a load before its first tag (slots emptied at the start): no cockpit yet
	hud.AfterFrame();
	Cockpit next;
	engine.cockpit = &next;
	CHECK(hud.OnChange(next.data(), 0, 1) == HudChange::RunGame);
	hud.Restore(0);               // the old battle's slot 0 is gone: the next battle's base comes back, on its own cockpit
	hud.AfterFrame();
	CHECK(mine.words == gone);
	CHECK(engine.calls.size() <= 1);
	for (const ShowCall& call : engine.calls) CHECK(call.side == 0);
}

// Stubs for the hooked functions: change (fastcall, ecx = index, edx = data) stores the index in data[0]; the cancels
// (stdcall data, n / fastcall data, edx, n) store n in data[0]; refresh (thiscall, ecx = bars, side) stores the side in
// bars[0].
void PutStubs(FakeImage& image) {
	image.Put(0x3000, {0x55, 0x8B, 0xEC, 0x89, 0x0A, 0x5D, 0xC2, 0x04, 0x00});
	image.Put(0x3100, {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x0C, 0x8B, 0x4D, 0x08, 0x89, 0x01, 0x5D, 0xC2, 0x08, 0x00});
	image.Put(0x3200, {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x89, 0x01, 0x5D, 0xC2, 0x04, 0x00});
	image.Put(0x3300, {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x89, 0x01, 0x5D, 0xC2, 0x04, 0x00});
	// The announcer's request (thiscall, ecx = actor, id) stores the id in actor[0]; its clear stores -1 there.
	image.Put(0x3400, {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x89, 0x01, 0x5D, 0xC2, 0x04, 0x00});
	image.Put(0x3500, {0xC7, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xC3});
}

const short kChangePrologue[] = {0x55, 0x8B, 0xEC, 0x89, 0x0A};
const short kCancelPrologue[] = {0x55, 0x8B, 0xEC, 0x8B, 0x45};

BattleAddresses TestTable() {
	BattleAddresses a;
	a.hud.change = Code{kPreferredBase + 0x3000, kChangePrologue};
	a.hud.cancelSwaps = Code{kPreferredBase + 0x3100, kCancelPrologue};
	a.hud.cancelEvents = Code{kPreferredBase + 0x3200, kCancelPrologue};
	a.hud.refresh = Code{kPreferredBase + 0x3300, kCancelPrologue};
	a.hud.announce = Code{kPreferredBase + 0x3400, kCancelPrologue};
	a.hud.clearAnnouncer = Code{kPreferredBase + 0x3500, kCancelPrologue};
	return a;
}

void CallAnnounce(FakeImage& image, std::int32_t* actor, int id) {
	reinterpret_cast<void(__thiscall*)(std::int32_t*, int)>(image.At(0x3400))(actor, id);
}

void TheAnnouncerHookAbsorbsAReplayAndTheGameHudPlaysAndClears() {
	FakeImage image(0);
	PutStubs(image);
	std::int32_t actor = 0;
	HudResync hud;
	HookSet hooks;
	hud.InstallInto(hooks, TestTable(), image.At(0));
	CHECK(hooks.Commit());
	hud.SetReplaying(true);
	CallAnnounce(image, &actor, 5);                // no netplay battle: the game's own
	CHECK_EQ(actor, 5);
	hud.BeginBattle();
	hud.SetReplaying(false);
	CallAnnounce(image, &actor, 0);                // live: played
	CHECK_EQ(actor, 0);
	hud.Save(0);
	CallAnnounce(image, &actor, 2);
	CHECK_EQ(actor, 2);
	hud.Restore(0);
	hud.SetReplaying(true);
	actor = 7;
	CallAnnounce(image, &actor, 2);                // the replay's request never reaches the movie
	CHECK_EQ(actor, 7);
	hud.SetReplaying(false);
	hud.AfterFrame();
	CHECK_EQ(actor, 7);                            // the same request as shown: the banner goes on
	hud.Restore(0);
	hud.AfterFrame();                              // taken back: the game's clear
	CHECK_EQ(actor, -1);
	hud.Save(1);
	hud.Restore(1);
	hud.SetReplaying(true);
	CallAnnounce(image, &actor, 3);
	hud.SetReplaying(false);
	hud.AfterFrame();                              // first met in a replay: the game's request through the trampoline
	CHECK_EQ(actor, 3);
	hud.EndBattle();
}

// The cockpit as the game lays it out: its critical section 0x44 before the data, the bars' object at +0x100.
struct alignas(16) GameLayout {
	std::uint8_t bytes[0x200]{};
	std::uint8_t* Data() { return bytes + 0x44; }
	std::uint32_t* Cache() { return reinterpret_cast<std::uint32_t*>(Data() + 8); }
	std::uint32_t& Word0() { return *reinterpret_cast<std::uint32_t*>(Data()); }
	std::uint32_t& Bars() { return *reinterpret_cast<std::uint32_t*>(bytes + 0x100); }
	GameLayout() { InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(bytes)); }
	~GameLayout() { DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(bytes)); }
};

void CallChange(FakeImage& image, std::uint32_t index, std::uint8_t* data, int side) {
	reinterpret_cast<void(__fastcall*)(std::uint32_t, std::uint8_t*, int)>(image.At(0x3000))(index, data, side);
}
void CallCancelSwaps(FakeImage& image, std::uint8_t* data, int n) {
	reinterpret_cast<void(__stdcall*)(std::uint8_t*, int)>(image.At(0x3100))(data, n);
}
void CallCancelEvents(FakeImage& image, std::uint8_t* data, int n) {
	reinterpret_cast<void(__fastcall*)(std::uint8_t*, void*, int)>(image.At(0x3200))(data, nullptr, n);
}

void TheHooksFollowTheNetplayBattleAndTheGameCockpitSwapsTheBars() {
	FakeImage image(0);
	PutStubs(image);
	GameLayout cockpit;
	HudResync hud;
	HookSet hooks;
	hud.InstallInto(hooks, TestTable(), image.At(0));
	CHECK(hooks.Commit());
	hud.SetReplaying(false);

	CallChange(image, 4, cockpit.Data(), 0);       // no netplay battle: the game's swap, the cancels pass n through
	CHECK_EQ(cockpit.Word0(), 4u);
	CallCancelSwaps(image, cockpit.Data(), 5);
	CHECK_EQ(cockpit.Word0(), 5u);
	CallCancelEvents(image, cockpit.Data(), 6);
	CHECK_EQ(cockpit.Word0(), 6u);

	hud.BeginBattle();
	cockpit.Cache()[0] = 1;
	CallChange(image, 7, cockpit.Data(), 0);       // adopted, live: the game's swap runs
	CHECK_EQ(cockpit.Word0(), 7u);
	CallCancelSwaps(image, cockpit.Data(), 5);     // R52: n = 0
	CHECK_EQ(cockpit.Word0(), 0u);
	cockpit.Word0() = 9;
	CallCancelEvents(image, cockpit.Data(), 6);
	CHECK_EQ(cockpit.Word0(), 0u);

	hud.SetReplaying(true);
	cockpit.Word0() = 11;
	CallChange(image, 8, cockpit.Data(), 0);       // a replayed swap never reaches the game
	hud.SetReplaying(false);
	CHECK_EQ(cockpit.Word0(), 11u);
	CHECK_EQ(cockpit.Cache()[0], 8u);
	CHECK_EQ(cockpit.Cache()[1], 1u);

	cockpit.Bars() = 99;
	hud.Restore(0);                                // the cache before the first tag: side 0 back on 1
	hud.AfterFrame();                              // the bars were on 7: the game's change and refresh, once
	CHECK_EQ(cockpit.Word0(), 1u);
	CHECK_EQ(cockpit.Bars(), 0u);
	hud.EndBattle();
	CallCancelSwaps(image, cockpit.Data(), 5);
	CHECK_EQ(cockpit.Word0(), 5u);
}

void AWrongBuildIsRefusedBeforeAnythingIsHooked() {
	FakeImage image(0);
	PutStubs(image);
	image.Put(0x3200, {0x55, 0x8B, 0xEC, 0x90, 0x90}); // not the cancel's prologue
	HudResync hud;
	HookSet hooks;
	hud.InstallInto(hooks, TestTable(), image.At(0));
	const HookResult result = hooks.Commit();
	CHECK(result.status == HookStatus::TargetMismatch);
	CHECK_EQ(result.hook, std::string("hud.cancelEvents"));
	GameLayout cockpit;
	CallChange(image, 4, cockpit.Data(), 0);
	CHECK_EQ(cockpit.Word0(), 4u);
}

} // namespace

int main() {
	ATagThatIsRolledBackRestoresTheShownSide();
	ATagThatAppearsOnlyAfterARollbackIsShownOnce();
	NoChangeMeansNoEngineCall();
	AReplayNeverTouchesTheShownState();
	OnlyTheFollowedCockpitInANetplayBattleIsAbsorbed();
	AReplayAcrossTheKnockOutLeavesTheBannerPlaying();
	AKnockOutTheRollbackTookBackClearsTheBanner();
	AnAnnouncementFirstMetInAReplayPlaysOnceAfterIt();
	OnlyTheFollowedAnnouncerInANetplayBattleIsAbsorbed();
	TheHooksFollowTheNetplayBattleAndTheGameCockpitSwapsTheBars();
	TheAnnouncerHookAbsorbsAReplayAndTheGameHudPlaysAndClears();
	AWrongBuildIsRefusedBeforeAnythingIsHooked();
	std::puts("hud_resync_test: ok");
	return 0;
}
