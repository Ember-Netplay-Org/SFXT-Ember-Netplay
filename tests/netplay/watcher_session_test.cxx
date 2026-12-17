// RollbackSession's watchers (src/netplay/WatcherStreams, RollbackSessionWatch.cxx; docs/design/EMBER_SPECTATE.md, "Tests and lab"): two
// fighters in one process over an impaired link (SessionPair) and a third session watching P1's stream over a plain
// loopback link. Each case is one CTest test (tests/netplay/netplay.cmake), named by its argument (none: watch):
//
//   watch   3,000 frames at delay 2 over the bad link: the watcher plays every frame P1 streamed, never loads, saves
//           every frame, and its checkpoints are P1's, every one; its state at the end is the fighters'.
//   drop    at a 60 Hz fight cadence the watcher goes silent at frame 300: P1 keeps it for SpectatorPolicy's 8 s of
//           samples without gain, then drops it (its slot handed over once) and the fight goes on to frame 900 in
//           step, never held by it.
//   outage  the watcher goes silent for 150 frames (under 3 s) after frame 300 and returns to a stream P1 kept:
//           nothing is dropped, it plays every frame, and its checkpoints are P1's.
//   late    a watcher P1 adds never comes: P1 runs once the watchers' sync deadline (1 s here) is past, and drops it.
//   keep    at frame 900 P1 keeps its session for the watcher and P2 leaves: P1 never fails (past GGPO's disconnect
//           tolerance), its game is not called again, and the watcher plays to P1's last confirmed frame.

#include "SessionPair.hxx"

#include <cstring>
#include <limits>
#include <windows.h>
#include <mmsystem.h>

using namespace sfxt::netplay;
using namespace sfxt::netplay::testbed;
using Clock = std::chrono::steady_clock;
using StepResult = RollbackSession::StepResult;

namespace {

const ImpairedLink::Shape kBadLink = {25, 10, 17};
constexpr std::size_t kWatcherSlot = 2;
// A 60 Hz cadence for a real-time stream: GGPO's 1,023-frame pending-output window and SpectatorPolicy's 8 s of
// samples assume the fight runs at about 60 frames a second.
constexpr std::chrono::milliseconds kFightFrameMs{16};

void __cdecl OnGgpoAssertion(const char* message)
{
	std::fprintf(stderr, "GGPO assertion: %s\n", message ? message : "");
	std::exit(1);
}

double SecondsSince(Clock::time_point start)
{
	return std::chrono::duration<double>(Clock::now() - start).count();
}

// A watching copy: its own game, its session on P1's stream, the checkpoints it published.
struct Watcher {
	MockBattle game;
	RollbackSession session{game};
	std::uint16_t port = ImpairedLink::FreePort();
	std::vector<Checkpoint> checkpoints;
	bool silent = false; // stops stepping and polling: a copy gone quiet

	WatcherStreams::Watcher AsP1Sees() const { return {kWatcherSlot, "127.0.0.1", port}; }

	void Start(std::uint16_t p1Port)
	{
		const RollbackSession::Config config{WatcherSeat{{port, {"127.0.0.1", p1Port}}}, StderrLog("W")};
		std::string error;
		if (!session.Start(config, &error)) std::fprintf(stderr, "the watcher did not start: %s\n", error.c_str());
		CHECK(session.Live());
	}

	void Tick()
	{
		if (silent) return;
		session.Step(SfxtInput{});
		Take();
	}

	void Poll()
	{
		if (silent) return;
		session.Poll();
		Take();
	}

private:
	void Take()
	{
		while (const auto taken = session.TakeConfirmedCheckpoint()) checkpoints.push_back(taken->checkpoint);
	}
};

// Polls the fighters and the watcher until all three run.
void SynchronizeAll(SessionPair& pair, Watcher& watcher)
{
	const auto deadline = Clock::now() + std::chrono::seconds(10);
	while (!(pair.sessions[0].Running() && pair.sessions[1].Running() && watcher.session.Running())) {
		CHECK(Clock::now() < deadline);
		pair.Poll();
		watcher.Poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	pair.link.Arm();
}

// Ticks the fighters to `frames` every `frameMs` (kTickMs by default), the watcher stepping beside them; `atFrame` runs
// once each tick with P1's frame. False on a fighter's failure or past the deadline.
template <class AtFrame>
bool RunAll(SessionPair& pair, Watcher& watcher, int frames, std::chrono::seconds limit, AtFrame atFrame,
            std::chrono::milliseconds frameMs = kTickMs)
{
	const auto deadline = Clock::now() + limit;
	auto next = Clock::now();
	while (pair.sessions[0].Frame() < frames || pair.sessions[1].Frame() < frames) {
		if (pair.sessions[0].Failed() || pair.sessions[1].Failed() || Clock::now() > deadline) return false;
		while (Clock::now() < next) {
			pair.link.Pump();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		next += frameMs;
		pair.Tick(frames);
		watcher.Tick();
		atFrame(pair.sessions[0].Frame());
	}
	return true;
}

// Steps the watcher (polling P1 beside it) until it has played `frames` frames; false past the deadline.
bool WatchTo(SessionPair& pair, Watcher& watcher, int frames)
{
	const auto deadline = Clock::now() + std::chrono::seconds(10);
	while (watcher.session.Frame() < frames) {
		if (watcher.session.Failed() || Clock::now() > deadline) return false;
		pair.Poll();
		watcher.Tick();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	watcher.Poll();
	return true;
}

void Report(const char* name, const Watcher& watcher)
{
	const RollbackSession::Stats& s = watcher.session.GetStats();
	const RollbackSession::CatchUp caught = watcher.session.WatcherCatchUp().value_or(RollbackSession::CatchUp{});
	std::printf("%s: watcher at frame %d: %llu frames (%llu catching up, largest backlog %d), %llu stalls, %zu checkpoints, "
		"%d saves, %d loads\n", name, watcher.session.Frame(), static_cast<unsigned long long>(s.advanced),
		static_cast<unsigned long long>(caught.caughtUp), caught.largestBacklog, static_cast<unsigned long long>(s.stalls),
		watcher.checkpoints.size(), watcher.game.CallCount().saves, watcher.game.CallCount().loads);
}

void WatchesInStep()
{
	constexpr int kFrames = 3000, kDelay = 2;
	Watcher watcher;
	SessionPair pair(kBadLink, kDelay, kDelay, {watcher.AsP1Sees()});
	watcher.Start(pair.link.PeerPort(0));
	CHECK_EQ(pair.sessions[0].ServedWatchers(), std::size_t{1});
	CHECK_EQ(pair.sessions[1].ServedWatchers(), std::size_t{0}); // only P1 streams
	SynchronizeAll(pair, watcher);
	CHECK(RunAll(pair, watcher, kFrames, std::chrono::seconds(45), [](int) {}));
	CHECK(pair.Settle(kFrames));
	CHECK(WatchTo(pair, watcher, kFrames));

	const RollbackSession& w = watcher.session;
	CHECK(!w.Failed());
	CHECK_EQ(w.Frame(), kFrames);
	CHECK_EQ(w.LastConfirmedFrame(), kFrames - 1);
	CHECK_EQ(watcher.game.CallCount().loads, 0);
	CHECK_EQ(watcher.game.CallCount().saves, kFrames + 1); // frame 0, then each frame after the one before
	CHECK_EQ(watcher.game.CallCount().advances, kFrames);
	CHECK_EQ(watcher.game.InputViolations(), 0);
	CHECK_EQ(static_cast<std::uint64_t>(w.GetStats().advanced), static_cast<std::uint64_t>(kFrames));
	CHECK_EQ(watcher.checkpoints.size(), static_cast<std::size_t>(kFrames / sf4e::statehash::CheckpointInterval));
	CHECK(watcher.checkpoints == pair.checkpoints[0]);
	CHECK(pair.checkpoints[0] == pair.checkpoints[1]);
	CHECK_EQ(watcher.game.LiveHash(HashScope::Peers), pair.games[0].LiveHash(HashScope::Peers));
	CHECK_EQ(pair.sessions[0].ServedWatchers(), std::size_t{1});
	CHECK(pair.sessions[0].TakeDroppedWatchers().empty());
	// P1 streams its inputs kDelay frames ahead of the frame it plays, so up to kDelay of them may have arrived past the
	// last frame watched, depending on when the link delivered them.
	CHECK(w.WatchedBacklog() >= 0 && w.WatchedBacklog() <= kDelay);
	Report("watch", watcher);
}

void DropsASilentWatcher()
{
	// At kTickMs the fight runs four times faster than its stream, so GGPO's own 1,023-frame pending-output window
	// would fill before SpectatorPolicy's 8 s of slow samples elapsed. Play at a 60 Hz cadence instead.
	constexpr int kFrames = 900, kSilentFrom = 300;
	Watcher watcher;
	SessionPair pair(kBadLink, 2, 2, {watcher.AsP1Sees()});
	watcher.Start(pair.link.PeerPort(0));
	SynchronizeAll(pair, watcher);
	std::vector<std::size_t> dropped;
	double droppedAfter = -1;
	Clock::time_point silentAt{};
	CHECK(RunAll(pair, watcher, kFrames, std::chrono::seconds(45), [&](int frame) {
		if (!watcher.silent && frame >= kSilentFrom) {
			watcher.silent = true;
			silentAt = Clock::now();
		}
		for (const std::size_t slot : pair.sessions[0].TakeDroppedWatchers()) {
			dropped.push_back(slot);
			droppedAfter = SecondsSince(silentAt);
		}
	}, kFightFrameMs));
	CHECK(pair.Settle(kFrames));
	CHECK_EQ(dropped.size(), std::size_t{1});
	CHECK_EQ(dropped.front(), kWatcherSlot);
	CHECK_EQ(pair.sessions[0].ServedWatchers(), std::size_t{0});
	CHECK(!pair.sessions[0].Failed() && !pair.sessions[1].Failed());
	CHECK(pair.checkpoints[0] == pair.checkpoints[1]);
	CHECK_EQ(pair.checkpoints[0].size(), static_cast<std::size_t>(kFrames / sf4e::statehash::CheckpointInterval));
	// The policy's samples count from RUNNING with SyncDeadlineMs of grace, so the watcher is kept through 8 s of
	// silence without a gain; its first slow sample waits for the backlog to pass SlowFrames, and a drop is taken
	// on the next tick.
	CHECK(droppedAfter >= 8.0 && droppedAfter <= 10.0);
	std::printf("drop: the silent watcher was dropped %.2f s after it went quiet; the fight played %d frames in step\n", droppedAfter,
		pair.sessions[0].Frame());
}

void SurvivesABriefOutage()
{
	constexpr int kFrames = 900, kSilentFrom = 300, kSilentFrames = 150;
	Watcher watcher;
	SessionPair pair(kBadLink, 2, 2, {watcher.AsP1Sees()});
	watcher.Start(pair.link.PeerPort(0));
	SynchronizeAll(pair, watcher);
	bool wentSilent = false;
	std::vector<std::size_t> dropped;
	CHECK(RunAll(pair, watcher, kFrames, std::chrono::seconds(45), [&](int frame) {
		if (!wentSilent && frame >= kSilentFrom) {
			wentSilent = true;
			watcher.silent = true;
		}
		if (wentSilent && frame >= kSilentFrom + kSilentFrames) watcher.silent = false;
		for (const std::size_t slot : pair.sessions[0].TakeDroppedWatchers()) dropped.push_back(slot);
	}, kFightFrameMs));
	CHECK(pair.Settle(kFrames));
	CHECK(dropped.empty());
	CHECK(!pair.sessions[0].Failed() && !pair.sessions[1].Failed());
	CHECK_EQ(pair.sessions[0].ServedWatchers(), std::size_t{1});
	CHECK(WatchTo(pair, watcher, kFrames));
	CHECK(pair.sessions[0].TakeDroppedWatchers().empty());
	const RollbackSession& w = watcher.session;
	CHECK(!w.Failed());
	CHECK_EQ(w.Frame(), kFrames);
	CHECK_EQ(w.LastConfirmedFrame(), kFrames - 1);
	CHECK_EQ(watcher.game.CallCount().loads, 0);
	CHECK_EQ(watcher.game.CallCount().saves, kFrames + 1);
	CHECK_EQ(watcher.game.CallCount().advances, kFrames);
	CHECK_EQ(watcher.game.InputViolations(), 0);
	CHECK_EQ(watcher.checkpoints.size(), static_cast<std::size_t>(kFrames / sf4e::statehash::CheckpointInterval));
	CHECK(watcher.checkpoints == pair.checkpoints[0]);
	Report("outage", watcher);
}

void RunsWithoutALateWatcher()
{
	Watcher absent; // P1 adds it; it never starts
	const auto started = Clock::now();
	SessionPair pair(kBadLink, 0, 0, {absent.AsP1Sees()}, 1000);
	pair.Synchronize();
	const double ranAfter = SecondsSince(started);
	CHECK(ranAfter < 4.0);
	CHECK(pair.RunTo(300, std::chrono::seconds(20)));
	const std::vector<std::size_t> dropped = pair.sessions[0].TakeDroppedWatchers();
	CHECK_EQ(dropped.size(), std::size_t{1});
	CHECK_EQ(dropped.front(), kWatcherSlot);
	CHECK(!pair.sessions[0].Failed() && !pair.sessions[1].Failed());
	std::printf("late: the fight ran %.2f s after the start without the absent watcher, which was dropped\n", ranAfter);
}

void KeepsTheSessionForTheWatcher()
{
	constexpr int kFrames = 900;
	Watcher watcher;
	SessionPair pair(kBadLink, 2, 2, {watcher.AsP1Sees()});
	watcher.Start(pair.link.PeerPort(0));
	SynchronizeAll(pair, watcher);
	CHECK(RunAll(pair, watcher, kFrames, std::chrono::seconds(30), [](int) {}));
	RollbackSession& p1 = pair.sessions[0];
	CHECK(p1.DrainWatchers());
	CHECK(p1.Draining());
	pair.sessions[1].Close();
	const MockBattle::Calls atKeep = pair.games[0].CallCount();
	const auto kept = Clock::now();
	while (SecondsSince(kept) < 10.0) { // past GGPO's disconnect tolerance for the gone fighter
		pair.Poll(); // P1's checkpoints taken as before; P2's session is closed
		watcher.Tick();
		std::this_thread::sleep_for(kTickMs);
	}
	CHECK(p1.Live() && !p1.Failed());
	CHECK_EQ(pair.games[0].CallCount().saves, atKeep.saves);
	CHECK_EQ(pair.games[0].CallCount().loads, atKeep.loads);
	CHECK_EQ(pair.games[0].CallCount().advances, atKeep.advances);
	CHECK(!watcher.session.Failed());
	CHECK_EQ(watcher.session.Frame(), p1.LastConfirmedFrame() + 1);
	CHECK(watcher.checkpoints.size() >= static_cast<std::size_t>(kFrames / sf4e::statehash::CheckpointInterval) - 1);
	for (std::size_t i = 0; i < watcher.checkpoints.size(); ++i) CHECK(watcher.checkpoints[i] == pair.checkpoints[0].at(i));
	p1.Close();
	CHECK(!p1.Live() && !p1.Draining());
	Report("keep", watcher);
}

} // namespace

int main(int argc, char** argv)
{
	CHECK(argc <= 2);
	WSADATA winsock{};
	CHECK(WSAStartup(MAKEWORD(2, 2), &winsock) == 0);
	timeBeginPeriod(1);
	ggpo_set_assert_handler(OnGgpoAssertion);
	const char* which = argc == 2 ? argv[1] : "watch";
	if (!std::strcmp(which, "watch")) WatchesInStep();
	else if (!std::strcmp(which, "drop")) DropsASilentWatcher();
	else if (!std::strcmp(which, "outage")) SurvivesABriefOutage();
	else if (!std::strcmp(which, "late")) RunsWithoutALateWatcher();
	else if (!std::strcmp(which, "keep")) KeepsTheSessionForTheWatcher();
	else CHECK(!"unknown case");
	timeEndPeriod(1);
	WSACleanup();
	std::printf("watcher session %s: passed\n", which);
	return 0;
}
