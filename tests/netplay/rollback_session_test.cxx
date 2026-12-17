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
//   intro            both games watch until a single remote Start, then skip on the same confirmed gate.
//   rematch          the rematch prompt over ignored frames, the two choices made
//                    apart: both games hold and end on the same frames (gates),
//                    with equal checkpoints and records.
//   letsgo           both players on the prompt, then P2's time runs out: both
//                    sessions call the hold over on the same gate, decide Run
//                    from then on, and neither machine sends its bits again.
//   slowprompt       both players on the prompt for 300 frames over a link of
//                    100 ms each way: the machines wait only at the prompt's
//                    gates, not on every frame.
//   stalltap         a tap refused by the prediction barrier reaches both
//                    players once, but never combines with another attack.
//   synctest         GGPO's own synctest backend over the same callbacks (also
//                    what a run without an argument does).

#include "SessionPair.hxx"

#include "netplay/ConfirmedPrompts.hxx"
#include "netplay/PadButtons.hxx"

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
// A long way off (the field's 2v2 of 2026-12-10): 100 ms each way, three times the input delay of 2.
const ImpairedLink::Shape kFarLink = {100, 0, 0};

// The first prompt gate at or after `frame` (netplay/ConfirmedPrompts.hxx): where the words of `frame` first decide.
constexpr int GateFrom(int frame)
{
	return (frame + kPromptGateFrames - 1) / kPromptGateFrames * kPromptGateFrames;
}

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

	// A replay's frames (docs/design/EMBER_REPLAYS.md section 3): both machines made the same frames final.
	CHECK_EQ(pair.inputs[0].size(), static_cast<std::size_t>(kFrames));
	CHECK(pair.inputs[0] == pair.inputs[1]);
	MockBattle replayed;
	std::size_t reached = 0;
	for (int frame = 0; frame < kFrames; ++frame) {
		// Each frame exactly as the session played it, decisions included.
		const std::size_t at = static_cast<std::size_t>(frame);
		replayed.Advance(sfxt::netplay::ReplayFrame(pair.inputs[0][at]), FramePass::Live);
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

// Play the opening ignored frames as either cinematic. Only a matching Start request may shorten it.
void SceneRequest(Scene scene, bool press, int delayP1, int delayP2)
{
	constexpr int kFrames = 90;
	SessionPair pair(kCleanLink, delayP1, delayP2);
	for (auto& game : pair.games) game.openingScene = scene;
	pair.promptBits = [=](int side, int frame) {
		return SceneWord(frame < MockBattle::kIntroFrames ? scene : Scene::None, press && side == 1 && frame >= 7);
	};
	pair.Synchronize();
	CHECK(pair.RunTo(kFrames, std::chrono::seconds(20)));
	CHECK(!pair.sessions[0].Failed() && !pair.sessions[1].Failed());
	const int first[2] = {pair.games[0].IntroSkips().first, pair.games[1].IntroSkips().first};
	CHECK_EQ(first[0], press ? kPromptGateFrames : -1);
	CHECK_EQ(pair.games[0].IntroSkips().live, press ? MockBattle::kIntroFrames - kPromptGateFrames : 0);
	CHECK(pair.games[0].IntroSkips() == pair.games[1].IntroSkips());
	CHECK_EQ(pair.games[0].InputViolations(), 0);
	CHECK_EQ(pair.games[1].InputViolations(), 0);
	CHECK(pair.Settle(kFrames));
	CHECK(pair.checkpoints[0] == pair.checkpoints[1]);
	CHECK(pair.inputs[0] == pair.inputs[1]);
	std::printf("scene %d: P2 press %d, first skip %d on both, %d frames played with it, %llu held\n", static_cast<int>(scene), press, first[0],
		pair.games[0].IntroSkips().live, static_cast<unsigned long long>(pair.sessions[0].GetStats().stalls));
}

void SkipsTheIntroTogether()
{
	SceneRequest(Scene::Intro, true, 2, 2);
	SceneRequest(Scene::Intro, false, 2, 3);
	SceneRequest(Scene::Floor, true, 0, 3);
	SceneRequest(Scene::Floor, false, 3, 0);
}

// The rematch prompt over ignored frames (the WIN's, here the intro's): P1 is asked from frame 5 and chooses Rematch at
// 40; P2 is asked from 8 and chooses at kLater, over a link slower than the input delay, so each machine's guess of the
// other's word stays the stale one through the ignored frames (netplay/ConfirmedPrompts.hxx). Both must hold the same
// frames and end on the same one, the first gate P2's choice is played on, with the same checkpoints: the mock's world
// counts a held frame and restarts its round on End, as the game's Restart does. Each gate's decision lasts until the
// next gate, so the frames between gates hold or end with it.
void DecidesTheRematchTogether()
{
	constexpr int kDelay = 2;
	static constexpr int kLater = 70;
	static constexpr int kPromptEnds = 100; // the bits stop, as the runtime's do once the next game runs
	SessionPair pair(kCleanLink, kDelay, kDelay);
	pair.promptBits = [](int side, int frame) -> std::uint32_t {
		const int asked = side ? 8 : 5, chose = side ? kLater : 40;
		if (frame < asked || frame >= kPromptEnds) return 0;
		return frame < chose ? sf4e::rematch::AskingBit : sf4e::rematch::ChoiceBit;
	};
	pair.Synchronize();
	constexpr int kFrames = GateFrom(kPromptEnds + kDelay) + 30;
	CHECK(pair.RunTo(kFrames, std::chrono::seconds(20)));
	CHECK(!pair.sessions[0].Failed() && !pair.sessions[1].Failed());
	const MockBattle::Decided holds = pair.games[0].RematchHolds(), ends = pair.games[0].RematchEnds();
	CHECK_EQ(holds.first, GateFrom(8 + kDelay));
	CHECK_EQ(holds.live, GateFrom(kLater + kDelay) - GateFrom(8 + kDelay));
	CHECK_EQ(ends.first, GateFrom(kLater + kDelay));
	CHECK_EQ(ends.live, GateFrom(kPromptEnds + kDelay) - GateFrom(kLater + kDelay));
	CHECK(pair.games[1].RematchHolds() == holds);
	CHECK(pair.games[1].RematchEnds() == ends);
	CHECK_EQ(pair.games[0].InputViolations(), 0);
	CHECK_EQ(pair.games[1].InputViolations(), 0);
	CHECK(pair.Settle(kFrames));
	CHECK(pair.checkpoints[0] == pair.checkpoints[1]);
	CHECK(pair.inputs[0] == pair.inputs[1]);
	std::printf("rematch: held from frame %d (%d frames), ended from %d (%d frames) on both, %llu/%llu held\n", holds.first,
		holds.live, ends.first, ends.live, static_cast<unsigned long long>(pair.sessions[0].GetStats().stalls),
		static_cast<unsigned long long>(pair.sessions[1].GetStats().stalls));
}

// A hold that lets go, between two machines: both on the prompt from frame 5, then P2's time runs out at frame 70 (its
// bits stop), and from 130 it would be asked again. Each machine's word is NetplayBattle::LocalPrompt's: no bits once its
// session says the hold is over (PromptOver). Both hold from the same gate, let go on the same gate (the first P2's
// silence is played on), call it over there, and decide Run to the end, so P2's later ask is never sent.
void LetsGoOfTheHoldTogether()
{
	constexpr int kDelay = 2;
	static constexpr int kTimedOut = 70, kAsksAgain = 130;
	constexpr int kFrames = GateFrom(kAsksAgain + kDelay) + 60;
	SessionPair pair(kCleanLink, kDelay, kDelay);
	pair.promptBits = [&pair](int side, int frame) -> std::uint32_t {
		if (pair.sessions[side].PromptOver() || frame < 5) return 0;
		return side == 1 && frame >= kTimedOut && frame < kAsksAgain ? 0 : sf4e::rematch::AskingBit;
	};
	pair.Synchronize();
	CHECK(pair.RunTo(kFrames, std::chrono::seconds(20)));
	CHECK(!pair.sessions[0].Failed() && !pair.sessions[1].Failed());
	const MockBattle::Decided holds = pair.games[0].RematchHolds();
	CHECK_EQ(holds.first, GateFrom(5 + kDelay));
	CHECK_EQ(holds.live, GateFrom(kTimedOut + kDelay) - GateFrom(5 + kDelay));
	CHECK(pair.games[1].RematchHolds() == holds);
	CHECK_EQ(pair.games[0].RematchEnds().live, 0);
	CHECK(pair.sessions[0].PromptOver() && pair.sessions[1].PromptOver());
	CHECK(pair.Settle(kFrames));
	CHECK(pair.checkpoints[0] == pair.checkpoints[1]);
	CHECK(pair.inputs[0] == pair.inputs[1]);
	std::printf("lets go: held from frame %d (%d frames) on both, over from %d\n", holds.first, holds.live,
		GateFrom(kTimedOut + kDelay));
}

// Both players on the prompt for 300 frames over a link whose one-way time (100 ms) is far over the input delay (2
// frames). The pair ticks every 4 ms, so GGPO's prediction window (8 frames past the last confirmed) alone keeps it near
// (8 + 2) frames per 100 ms: about 3.3 s for these frames. Before the gates (Beta 18 to 21) every prompt frame also waited
// for the other's word, the delay's frames per one-way time (2 per 100 ms: about 16 s here; the field's 2v2 of
// 2026-12-10 played its intros and WINs at half speed or less under "waiting for opponent"). Now only the gates wait,
// about 100 ms each, 11 of them, and both machines still decide alike.
void WaitsOnlyAtThePromptsGates()
{
	constexpr int kDelay = 2;
	constexpr int kAsked = 30, kFrames = kAsked + 300;
	SessionPair pair(kFarLink, kDelay, kDelay);
	pair.promptBits = [](int, int frame) -> std::uint32_t { return frame >= kAsked ? sf4e::rematch::AskingBit : 0; };
	pair.Synchronize();
	const auto started = Clock::now();
	CHECK(pair.RunTo(kFrames, std::chrono::seconds(30)));
	const double seconds = SecondsSince(started);
	CHECK(!pair.sessions[0].Failed() && !pair.sessions[1].Failed());
	CHECK(pair.games[0].RematchHolds() == pair.games[1].RematchHolds());
	CHECK_EQ(pair.games[0].RematchHolds().first, GateFrom(kAsked + kDelay));
	CHECK(seconds < 10.0);
	std::printf("slow prompt: %d frames in %.2f s over 100 ms each way, %llu/%llu held\n", kFrames, seconds,
		static_cast<unsigned long long>(pair.sessions[0].GetStats().stalls),
		static_cast<unsigned long long>(pair.sessions[1].GetStats().stalls));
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

// Pause P2 long enough to reach the real prediction barrier. Both histories
// must contain the same accepted input even if the press ended inside it.
void TapDuringStall(std::uint16_t tap, std::uint16_t resumed, std::uint16_t expected)
{
	using Step = RollbackSession::StepResult;
	SessionPair pair({0, 0, 0}, 0, 0);
	pair.Synchronize();
	CHECK(pair.RunTo(60, std::chrono::seconds(5)) && pair.Settle(60));
	auto& p1 = pair.sessions[0];
	while (p1.Step({}) == Step::Advanced) CHECK(p1.Frame() < 80);
	const int stalled = p1.Frame();
	CHECK(!pair.games[0].InputsIgnored());
	CHECK(p1.Step(SfxtInput{{tap, 0}, 0}) == Step::PredictionStall);
	CHECK(p1.Step({}) == Step::PredictionStall && p1.Frame() == stalled);
	CHECK(pair.RunTo(stalled, std::chrono::seconds(5)) && pair.Settle(stalled));
	CHECK(p1.Step(SfxtInput{{resumed, 0}, 0}) == Step::Advanced);
	CHECK(pair.RunTo(90, std::chrono::seconds(5)) && pair.Settle(90));
	for (const auto& history : pair.inputs) {
		const auto index = static_cast<std::size_t>(stalled);
		CHECK(history.size() > index + 1);
		CHECK_EQ(history[index].inputs.machine[0].pad[0], expected);
		CHECK_EQ(history[index + 1].inputs.machine[0].pad[0], ScriptedInput(0, stalled + 1).pad[0]);
	}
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
	else if (!std::strcmp(which, "rematch")) DecidesTheRematchTogether();
	else if (!std::strcmp(which, "letsgo")) LetsGoOfTheHoldTogether();
	else if (!std::strcmp(which, "slowprompt")) WaitsOnlyAtThePromptsGates();
	else if (!std::strcmp(which, "stalltap")) {
		TapDuringStall(kHp, 0, kHp); // SFxT HP, not SF4's 0x400
		TapDuringStall(kMp, kMk, kMk); // MP then MK must not become a tag
	}
	else if (!std::strcmp(which, "synctest")) PassesGgposSyncTest();
	else CHECK(!"unknown case");
	timeEndPeriod(1);
	WSACleanup();
	std::printf("rollback session %s: passed\n", which);
	return 0;
}
