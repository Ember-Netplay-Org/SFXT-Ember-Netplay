// RollbackSession (src/netplay) between two machines in one process: rung R1
// (b), (c) and (d) of docs/design/EMBER_ROLLBACK_CORE.md section 7. Each case
// is one CTest test (tests/netplay/netplay.cmake), named by its argument:
//
//   delay0, delay2   3,000 frames over a 25 ms link with 10 ms jitter that drops
//                    1 datagram in 17, both machines at that input delay: every
//                    confirmed checkpoint equal on both, at least 200 rollbacks,
//                    none deeper than 8 frames, no failure, and the game never
//                    handed an input it ignores. Both made the same inputs final
//                    for every frame (InputHistory), and those inputs alone play
//                    a fresh battle through every confirmed checkpoint: what a
//                    replay records is enough to play the match again.
//   desync           the control: the same link, one machine's game drifts from
//                    frame 1,000, and the checkpoints disagree from the first one
//                    after it (1,020), and on the next (1,050) too.
//   callbacks        a failure inside each callback that touches the game (save,
//                    load, a replayed frame), one match each: the session fails
//                    and is closed after the GGPO call, the game is never called
//                    again, and GGPO's frame count never falls short (its
//                    assertion would end the process).
//   disconnect       the link cut at frame 500: both machines warn, count down
//                    and fail as PeerLeft within 8.5 s.
//   intro            both players ask for the intro's skip, at different frames: both
//                    games decide it on the same frame, past the later ask + the wait,
//                    and neither before.
//   synctest         GGPO's own synctest backend over the same callbacks (also
//                    what a run without an argument does).

#include "SessionPair.hxx"

#include "netplay/IntroSkipPrompt.hxx"

#include <cstdlib>
#include <cstring>
#include <limits>
#include <windows.h>
#include <mmsystem.h>

using namespace sfxt::netplay;
using namespace sfxt::netplay::testbed;
using Clock = std::chrono::steady_clock;
using Failure = RollbackSession::Failure;

namespace {

double SecondsSince(Clock::time_point start)
{
	return std::chrono::duration<double>(Clock::now() - start).count();
}

void __cdecl OnGgpoAssertion(const char* message)
{
	std::fprintf(stderr, "GGPO assertion: %s\n", message ? message : "");
	std::exit(1);
}

const ImpairedLink::Shape kBadLink = {25, 10, 17};
const ImpairedLink::Shape kCleanLink = {25, 0, 0};

// R1 (b): two machines agree on every confirmed checkpoint through a bad link.
void PlaysInStep(int delay)
{
	constexpr int kFrames = 3000;
	const auto started = Clock::now();
	SessionPair pair(kBadLink, delay, delay);
	pair.Synchronize();
	CHECK(pair.RunTo(kFrames, std::chrono::seconds(45)));
	CHECK(pair.Settle(kFrames));

	const std::vector<Checkpoint>& p1 = pair.checkpoints[0];
	const std::vector<Checkpoint>& p2 = pair.checkpoints[1];
	CHECK_EQ(p1.size(), static_cast<std::size_t>(kFrames / sf4e::statehash::CheckpointInterval));
	CHECK(p1 == p2);
	CHECK_EQ(p1.back().frame, kFrames);
	CHECK_EQ(pair.games[0].LiveHash(HashScope::Peers), pair.games[1].LiveHash(HashScope::Peers));

	std::uint64_t rollbacks = 0;
	for (int side = 0; side < 2; ++side) {
		const RollbackSession& session = pair.sessions[side];
		const RollbackSession::Stats& s = session.GetStats();
		CHECK(!session.Failed());
		CHECK_EQ(session.Frame(), kFrames);
		CHECK(s.deepest <= GGPO_MAX_PREDICTION_FRAMES);
		CHECK_EQ(pair.games[side].InputViolations(), 0);
		CHECK_EQ(static_cast<std::uint64_t>(pair.games[side].CallCount().afterFrames), s.advanced);
		// The rematch prompt bits travel with the frame.
		CHECK_EQ(session.LastInputs().machine[1].prompt, ScriptedInput(1, kFrames - 1 - delay).prompt);
		rollbacks += s.rollbacks;
		std::printf("delay %d P%d: %llu frames, %llu rollbacks, deepest %d, %llu replayed, %llu held, %llu checkpoints, "
			"rounds %d:%d\n", delay, side + 1, static_cast<unsigned long long>(s.advanced),
			static_cast<unsigned long long>(s.rollbacks), s.deepest, static_cast<unsigned long long>(s.resimulated),
			static_cast<unsigned long long>(s.stalls), static_cast<unsigned long long>(s.checkpoints),
			pair.games[side].RoundsWon(0), pair.games[side].RoundsWon(1));
	}
	CHECK(rollbacks >= 200);

	// A replay's frames (docs/design/EMBER_REPLAYS.md section 3).
	CHECK_EQ(pair.inputs[0].size(), static_cast<std::size_t>(kFrames));
	// The two histories hold the same prompt words for every frame: those drive the intro skip and the rematch, and a
	// replay that dropped them would part from the recording. The pads of a frame the battle ignores are not compared:
	// PlayFrame records the synchronised inputs (pads included) before the game sees BattleInputs' zeros, so a frame's
	// ignored pads may still differ between the machines and neither game read them.
	for (std::size_t at = 0; at < pair.inputs[0].size() && at < pair.inputs[1].size(); ++at)
		for (int machine = 0; machine < 2; ++machine)
			CHECK_EQ(pair.inputs[0][at].machine[machine].prompt, pair.inputs[1][at].machine[machine].prompt);
	MockBattle replayed;
	std::size_t reached = 0;
	for (int frame = 0; frame < kFrames; ++frame) {
		// Each frame on the intro-skip decision its own synced prompts make, as the session plays it.
		const std::size_t at = static_cast<std::size_t>(frame);
		const sfxt::netplay::FrameInputs& recorded = pair.inputs[0][at];
		replayed.Advance(BattleInputs(recorded, replayed.InputsIgnored(), sfxt::netplay::IntroSkipDecision(recorded, frame)), FramePass::Live);
		if (reached < p1.size() && p1[reached].frame == frame + 1) {
			CHECK_EQ(replayed.LiveHash(HashScope::Peers), p1[reached].hash);
			++reached;
		}
	}
	CHECK_EQ(reached, p1.size());
	CHECK_EQ(replayed.InputViolations(), 0);
	CHECK_EQ(pair.sessions[0].Inputs().Refused() + pair.sessions[1].Inputs().Refused(), 0u);

	std::printf("delay %d: %zu equal checkpoints, %llu rollbacks, link passed %llu dropped %llu, %.1f s\n", delay, p1.size(),
		static_cast<unsigned long long>(rollbacks), static_cast<unsigned long long>(pair.link.Passed()),
		static_cast<unsigned long long>(pair.link.Dropped()), SecondsSince(started));
}

// The control for PlaysInStep: a real desync shows as unequal checkpoints,
// from the first checkpoint after it.
void SeesADesync()
{
	constexpr int kFrames = 1060, kDrift = 1000;
	SessionPair pair(kBadLink, 0, 0);
	pair.games[1].DesyncFrom(kDrift);
	pair.Synchronize();
	CHECK(pair.RunTo(kFrames, std::chrono::seconds(30)));
	CHECK(pair.Settle(kFrames));
	const std::vector<Checkpoint>& p1 = pair.checkpoints[0];
	const std::vector<Checkpoint>& p2 = pair.checkpoints[1];
	CHECK_EQ(p1.size(), p2.size());
	int firstDiffering = -1;
	for (std::size_t i = 0; i < p1.size(); ++i) {
		CHECK_EQ(p1[i].frame, p2[i].frame);
		if (firstDiffering < 0 && p1[i].hash != p2[i].hash) firstDiffering = p1[i].frame;
		if (firstDiffering >= 0) CHECK(p1[i].hash != p2[i].hash);
	}
	// State frame 1,001 is the first the drift changed; 1,020 the first checkpoint after it.
	CHECK_EQ(firstDiffering, 1020);
	CHECK_EQ(p1.back().frame, 1050);
	std::printf("desync: checkpoints differ from frame %d\n", firstDiffering);
}

// R1 (c): `arm` makes P1's game fail inside one kind of callback. The session
// fails as `expected`, is closed once that GGPO call returns, and never calls
// the game again; P2 is unaffected but for the silence.
void FailsInsideACallback(const char* name, Failure expected, void (*arm)(SessionPair&))
{
	SessionPair pair(kBadLink, 0, 0);
	arm(pair);
	pair.Synchronize();
	CHECK(!pair.RunTo(1000, std::chrono::seconds(30))); // ends at P1's failure
	RollbackSession& p1 = pair.sessions[0];
	CHECK(p1.Failed());
	CHECK(!p1.Live());
	CHECK_EQ(p1.GetFailure(), expected);
	CHECK(!pair.sessions[1].Failed());

	const MockBattle::Calls atClose = pair.games[0].CallCount();
	for (int tick = 0; tick < 50; ++tick) {
		pair.link.Pump();
		CHECK_EQ(p1.Step(ScriptedInput(0, p1.Frame())), RollbackSession::StepResult::Failed);
		p1.Poll();
		pair.sessions[1].Step(ScriptedInput(1, pair.sessions[1].Frame()));
		std::this_thread::sleep_for(kTickMs);
	}
	const MockBattle::Calls& after = pair.games[0].CallCount();
	CHECK_EQ(after.saves, atClose.saves);
	CHECK_EQ(after.loads, atClose.loads);
	CHECK_EQ(after.advances, atClose.advances);
	CHECK_EQ(after.afterFrames, atClose.afterFrames);
	std::printf("%s: failed at frame %d (%.*s) after %d rollbacks; the game was not called again\n", name, p1.Frame(),
		static_cast<int>(p1.FailureReason().size()), p1.FailureReason().data(), static_cast<int>(p1.GetStats().rollbacks));
}

void FailsInsideEveryCallback()
{
	FailsInsideACallback("save", Failure::StateLost, [](SessionPair& pair) { pair.games[0].RefuseSaveOf(120); });
	// Loads only come with rollbacks; the first one after frame 100 fails.
	FailsInsideACallback("load", Failure::StateLost, [](SessionPair& pair) { pair.games[0].FailLoadAfter(100); });
	// The host aborts from inside a replayed frame: the frame finishes, the rest
	// of the rollback is inert, the session closes after the call.
	FailsInsideACallback("advance", Failure::Aborted, [](SessionPair& pair) {
		pair.games[0].OnAdvance([&pair](int frame, FramePass pass) {
			if (pass == FramePass::Resim && frame >= 100 && !pair.sessions[0].Failed()) {
				pair.sessions[0].Abort("the host aborted inside a replayed frame");
			}
		});
	});
}

// R1 (d): a link cut at frame 500. Both machines hold at the prediction
// barrier, warn from 1.5 s, count down, and fail as PeerLeft within 8.5 s.
void LosesThePeer()
{
	SessionPair pair(kBadLink, 0, 0);
	pair.Synchronize();
	CHECK(pair.RunTo(500, std::chrono::seconds(20)));
	pair.link.Cut();
	const auto cut = Clock::now();
	bool warned = false;
	double failedAfter[2] = {-1, -1};
	while ((failedAfter[0] < 0 || failedAfter[1] < 0) && SecondsSince(cut) < 9.0) {
		pair.Tick(std::numeric_limits<int>::max()); // both go on stepping into the silence
		const RollbackSession::Link link = pair.sessions[0].LinkState();
		if (link.warning && SecondsSince(cut) > 3.0 && SecondsSince(cut) < 4.0) {
			warned = true;
			CHECK(link.disconnectCountdownMs > 3000 && link.disconnectCountdownMs < 6500);
		}
		for (int side = 0; side < 2; ++side) {
			if (failedAfter[side] < 0 && pair.sessions[side].Failed()) failedAfter[side] = SecondsSince(cut);
		}
		std::this_thread::sleep_for(kTickMs);
	}
	CHECK(warned);
	for (int side = 0; side < 2; ++side) {
		CHECK(failedAfter[side] > 0 && failedAfter[side] <= 8.5);
		CHECK_EQ(pair.sessions[side].GetFailure(), Failure::PeerLeft);
		std::printf("disconnect: P%d failed %.2f s after the cut at frame %d\n", side + 1, failedAfter[side],
			pair.sessions[side].Frame());
	}
}

// Both players ask for the intro's skip, at frames 5 and 8: the two battles skip it from the same frame, the later ask
// plus the wait (netplay/IntroSkipPrompt.hxx), through the session's stamped prompt.
void SkipsTheIntroTogether()
{
	SessionPair pair(kCleanLink, 2, 2);
	pair.Synchronize();
	CHECK(pair.RunTo(5, std::chrono::seconds(10)));
	pair.sessions[0].WantIntroSkip(5);
	CHECK(pair.RunTo(8, std::chrono::seconds(10)));
	pair.sessions[1].WantIntroSkip(8);
	constexpr int kLater = 8;
	CHECK(pair.RunTo(kLater + kIntroSkipConfirmLag + 30, std::chrono::seconds(20)));
	CHECK(!pair.sessions[0].Failed() && !pair.sessions[1].Failed());
	const int first[2] = {pair.games[0].FirstIntroSkipFrame(), pair.games[1].FirstIntroSkipFrame()};
	CHECK(first[0] >= 0);
	CHECK_EQ(first[0], first[1]);
	CHECK(first[0] >= kLater + kIntroSkipConfirmLag);
	CHECK_EQ(pair.games[0].IntroSkips(), pair.games[1].IntroSkips());
	CHECK_EQ(pair.games[0].InputViolations(), 0);
	CHECK_EQ(pair.games[1].InputViolations(), 0);
	std::printf("intro: both asked (5, 8); skipped from frame %d on both, %d frames played with it\n", first[0],
		pair.games[0].IntroSkips());
}

// GGPO's synctest backend replays 3 frames every frame and compares the
// saves' Local hashes; a correct game passes, frames and rollbacks counted.
void PassesGgposSyncTest()
{
	constexpr int kFrames = 600;
	MockBattle game;
	RollbackSession session(game);
	const RollbackSession::Config config{SyncTestSeat{3}, StderrLog("synctest")};
	std::string error;
	CHECK(session.Start(config, &error));
	for (int step = 0; session.Frame() < kFrames; ++step) {
		CHECK(step < 2 * kFrames);
		const RollbackSession::StepResult result = session.Step(ScriptedInput(0, session.Frame()));
		CHECK(result == RollbackSession::StepResult::Advanced || result == RollbackSession::StepResult::Waiting);
	}
	CHECK(!session.Failed());
	CHECK(session.GetStats().rollbacks > 0);
	CHECK(game.CallCount().resimulated > 0);
	CHECK_EQ(game.InputViolations(), 0);
	std::printf("synctest: %d frames, %llu rollbacks, %llu replayed\n", session.Frame(),
		static_cast<unsigned long long>(session.GetStats().rollbacks),
		static_cast<unsigned long long>(session.GetStats().resimulated));
}

} // namespace

int main(int argc, char** argv)
{
	CHECK(argc <= 2);
	WSADATA winsock{};
	CHECK(WSAStartup(MAKEWORD(2, 2), &winsock) == 0);
	timeBeginPeriod(1);
	ggpo_set_assert_handler(OnGgpoAssertion);
	const char* which = argc == 2 ? argv[1] : "synctest";
	if (!std::strcmp(which, "delay0")) PlaysInStep(0);
	else if (!std::strcmp(which, "delay2")) PlaysInStep(2);
	else if (!std::strcmp(which, "desync")) SeesADesync();
	else if (!std::strcmp(which, "callbacks")) FailsInsideEveryCallback();
	else if (!std::strcmp(which, "disconnect")) LosesThePeer();
	else if (!std::strcmp(which, "intro")) SkipsTheIntroTogether();
	else if (!std::strcmp(which, "synctest")) PassesGgposSyncTest();
	else CHECK(!"unknown case");
	timeEndPeriod(1);
	WSACleanup();
	std::printf("rollback session %s: passed\n", which);
	return 0;
}
