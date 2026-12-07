// GameBattle (src/battle/GameBattle.hxx) over the fake SFxT battle (FakeSfxt.hxx): the save and load steps in the fixed
// order, a failing step latched with no game call after it, the ignored-input frames, the result taken from a confirmed
// frame only; and the synctest (netplay::SyncTester, distances 1 to 8, random schedules and mispredictions) over the
// whole stack, clean on a correct battle, and catching and naming a store that forgets one extra (with the lab's kept
// bytes, the bytes too).

#include <algorithm>
#include <cstdio>
#include <utility>
#include <string>
#include <vector>

#include "FakeSfxt.hxx"
#include "netplay/ConfirmedPrompts.hxx"
#include "netplay/SyncTester.hxx"
#include "test_support.hxx"

using namespace sfxt_test;
using sfxt::battle::BattleResult;
using sfxt::battle::BattleStep;
using sfxt::battle::GameBattle;
using sfxt::battle::GameEvent;
using sfxt::battle::GameFailure;
using sfxt::battle::GameRestarted;
using sfxt::netplay::FrameInputs;
using sfxt::netplay::FramePass;
using sfxt::netplay::SyncTester;

namespace {

constexpr std::uint32_t kSeed = 0x5EED1234;

struct OrderClock final : sfxt::battle::StepClock {
	std::vector<BattleStep> steps;
	void Timed(BattleStep step, double) override { steps.push_back(step); }
	std::vector<BattleStep> Take() { return std::exchange(steps, {}); }
};

// What both players press on a frame: they close in and trade punches, so rounds end in KOs within a few hundred frames.
FrameInputs Scripted(int frame) {
	static constexpr std::uint16_t kMoves[] = {kForward, kForward | kPunch, kPunch, 0, kForward, kBack, kForward | kPunch, kPunch};
	FrameInputs inputs;
	for (int machine = 0; machine < 2; ++machine) {
		const std::uint32_t segment = static_cast<std::uint32_t>(frame) / static_cast<std::uint32_t>(3 + machine);
		const std::uint32_t mixed = segment * 2654435761u ^ static_cast<std::uint32_t>(machine + 1) * 0x9e3779b9u;
		inputs.machine[static_cast<std::size_t>(machine)].pad[0] = kMoves[mixed >> 29];
	}
	return inputs;
}

void Bind(FakeSfxt& b, int slots = 10) {
	std::string why;
	CHECK(b.Game().Bind(b.System(), kSeed, &why));
	CHECK(b.Game().PrepareSlots(slots, &why));
}

// The live frame as a session plays it: the inputs shaped by whether the frame reads them.
void Play(GameBattle& game, int frame) {
	game.Advance(sfxt::netplay::BattleInputs(Scripted(frame), game.InputsIgnored(), sfxt::netplay::DecidedBy(Scripted(frame))),
		FramePass::Live);
}

void SaveAndLoadRunEveryStepInTheFixedOrder() {
	FakeSfxt b;
	GameBattle& game = b.Game();
	OrderClock clock;
	game.SetStepClock(&clock);
	Bind(b);
	CHECK(game.Save(0, 0));
	using S = BattleStep;
	CHECK(clock.Take() == std::vector<S>({S::Mementos, S::Rings, S::Extras, S::Flow, S::Stream, S::Sound, S::Effects,
	                                      S::EffectsBooks, S::EffectsLinks, S::EffectsTraces, S::EffectsPools}));
	const std::int32_t clockAt0 = b.Clock();
	int healthAt55 = 0;
	for (int frame = 0; frame < 60; ++frame) {
		Play(game, frame);
		CHECK(game.Save((frame + 1) % 10, frame + 1));
		if (frame + 1 == 55) healthAt55 = b.Health(0) + b.Health(1);
	}
	CHECK(clock.steps.front() == S::Update);
	CHECK(std::count(clock.steps.begin(), clock.steps.end(), S::Rings) == 0); // the rings are checked once per battle
	clock.Take();
	CHECK(game.Save(1, 61)); // over frame 51
	CHECK(clock.Take() == std::vector<S>({S::Mementos, S::Extras, S::Flow, S::Stream, S::Sound, S::Effects, S::EffectsBooks,
	                                      S::EffectsLinks, S::EffectsTraces, S::EffectsPools}));
	CHECK(b.Clock() == clockAt0 + 60);
	CHECK(game.Load(5)); // frame 55
	CHECK(clock.Take() == std::vector<S>({S::Hold, S::FlowBefore, S::EffectsBefore, S::RestoreMementos, S::RestoreExtras, S::RestoreFlow,
	                                       S::RestoreStream, S::RestoreSound, S::RestoreEffects}));
	CHECK_EQ(b.Clock(), clockAt0 + 55); // the extras put the spawn clock back
	CHECK_EQ(b.Health(0) + b.Health(1), healthAt55);
	// The HUD's history: 62 records, 30 kept; the load of frame 55 (record 56) undid the 6 recorded after it.
	CHECK_EQ(b.HudHistory(), 24);
	for (int frame = 55; frame < 58; ++frame) {
		Play(game, frame);
		CHECK(game.Save((frame + 1) % 10, frame + 1));
	}
	CHECK_EQ(b.HudHistory(), 27);
	CHECK(game.Load(6)); // frame 56, saved again along this timeline: the 2 records after it
	CHECK_EQ(b.HudHistory(), 25);
	clock.Take();
	game.AfterFrame();
	CHECK(clock.Take() == std::vector<S>({S::AfterFrame}));
	CHECK(!b.soundRestored); // the sound Actor is never restored (R12)
	CHECK(!game.Failure());
	game.Unbind();
}

// A load the rings cannot serve any more (a round restarted since its save) latches the failure; from then on nothing
// reaches the game.
void AFailedStepLatchesAndTheGameIsNeverCalledAgain() {
	FakeSfxt b;
	GameBattle& game = b.Game();
	OrderClock clock;
	game.SetStepClock(&clock);
	Bind(b, 2);
	int frame = 0;
	while (!b.RoundRunning()) Play(game, frame++);
	CHECK(game.Save(0, frame)); // a Fight frame of round 1
	const int roundsBefore = b.RoundsWon(0) + b.RoundsWon(1);
	while (b.RoundsWon(0) + b.RoundsWon(1) == roundsBefore || !b.RoundRunning()) { // into round 2
		Play(game, frame++);
		CHECK(frame < 4000);
	}
	CHECK(game.Save(1, frame));
	clock.Take();
	CHECK(!game.Load(0));
	CHECK(game.Failure() == GameFailure::RingLostFrame);
	CHECK(std::string(game.StateFailure()) == sfxt::battle::Describe(GameFailure::RingLostFrame));
	CHECK(clock.Take() == std::vector<BattleStep>({BattleStep::Hold}));
	const int updates = b.updates;
	CHECK(!game.Save(1, frame));
	CHECK(!game.Load(1));
	game.Advance(sfxt::netplay::BattleInputs(Scripted(frame), false, sfxt::netplay::DecidedBy(Scripted(frame))), FramePass::Live);
	game.AfterFrame();
	CHECK(clock.steps.empty());
	CHECK_EQ(b.updates, updates);
	game.Unbind();
}

void AFrameSavedOutsideFightIsNeverLoaded() {
	FakeSfxt b;
	GameBattle& game = b.Game();
	Bind(b, 2);
	int frame = 0;
	while (b.InFight()) Play(game, frame++); // to the first KO's Finish scene
	CHECK(game.Save(0, frame));
	CHECK(!game.Load(0));
	CHECK(game.Failure() == GameFailure::NotAFightFrame);
	game.Unbind();
}

// R33/R34: inputs count only in a running round of Fight; a bound battle answers from the state it holds.
void InputsAreIgnoredOutsideARunningRoundOfFight() {
	FakeSfxt b;
	GameBattle& game = b.Game();
	CHECK(game.InputsIgnored()); // nothing bound
	Bind(b);
	CHECK(game.InputsIgnored()); // the intro
	int frame = 0;
	while (!b.RoundRunning()) Play(game, frame++);
	CHECK_EQ(frame, FakeSfxt::kIntroFrames);
	CHECK(!game.InputsIgnored());
	while (b.RoundRunning()) Play(game, frame++);
	CHECK(game.InputsIgnored()); // the KO
	game.Unbind();
}

// R38: the result comes from the first saved frame that counts the match, once that frame is confirmed, once; a load
// to before it takes the decision back until a replay saves it again.
void TheResultIsTakenOnlyFromAConfirmedFrame() {
	FakeSfxt b;
	GameBattle& game = b.Game();
	Bind(b);
	int frame = 0;
	CHECK(game.Save(0, 0));
	while (b.MatchesPlayed(0) == 0) {
		Play(game, frame++);
		CHECK(game.Save(frame % 10, frame));
		CHECK(frame < 4000);
	}
	const int decided = frame;
	CHECK(!game.TakeConfirmedEvent(decided - 2)); // input decided - 1 may still change
	CHECK(game.Load((decided - 3) % 10));
	CHECK(!game.TakeConfirmedEvent(decided + 100)); // the load took the decision back
	for (frame = decided - 3; frame < decided;) {
		Play(game, frame++);
		CHECK(game.Save(frame % 10, frame));
	}
	const std::optional<GameEvent> event = game.TakeConfirmedEvent(decided - 1);
	const BattleResult* result = event ? std::get_if<BattleResult>(&*event) : nullptr;
	CHECK(result != nullptr);
	CHECK_EQ(result->stateFrame, decided);
	CHECK_EQ(result->roundsWon[0], b.RoundsWon(0));
	CHECK_EQ(result->roundsWon[1], b.RoundsWon(1));
	CHECK_EQ(result->winnerSide, b.RoundsWon(0) > b.RoundsWon(1) ? 0 : 1);
	CHECK(result->roundsWon[result->winnerSide] == 2);
	CHECK(!game.TakeConfirmedEvent(decided + 100)); // once
	std::printf("result: frame %d, rounds %d-%d\n", decided, result->roundsWon[0], result->roundsWon[1]);
	game.Unbind();
}

// The lab's loop (SyncTestLab): every outer frame is a call of the game's update, which the driver turns into one
// synctest step; AfterFrame once after it.
SyncTester::Report RunSyncTest(FakeSfxt& b, const SyncTester::Config& config, int frames) {
	Bind(b);
	SyncTester tester(b.Game(), config);
	bool going = true;
	FakeProcess::Get().Drive().onUpdate = [&](BattleUpdate&) {
		going = tester.Step(Scripted(tester.Frame()));
		return b.Game().LastUpdateResult();
	};
	for (int frame = 0; frame < frames && going; ++frame) {
		FakeProcess::Get().CallUpdate(b.System());
		b.Game().AfterFrame();
	}
	FakeProcess::Get().Drive().onUpdate = nullptr;
	const SyncTester::Report report = tester.FirstMismatch();
	std::printf("synctest distance %d seed %u%s: %d frames, %d checks, deepest %d, matches %d, %s%s\n", config.distance,
	            config.scheduleSeed, config.mispredict ? " mispredict" : "", tester.Frame(), tester.Statistics().checks,
	            tester.Statistics().deepest, b.MatchesPlayed(0), report.verdict == SyncTester::Verdict::Clean ? "clean" : "MISMATCH ",
	            report.detail.c_str());
	b.Game().Unbind();
	return report;
}

void TheSyncTestFindsNothingAtEveryDistance() {
	for (int distance = 1; distance <= SyncTester::kMaxDistance; ++distance) {
		FakeSfxt b;
		SyncTester::Config config;
		config.distance = distance;
		config.scheduleSeed = 0x1000u + static_cast<std::uint32_t>(distance);
		CHECK(RunSyncTest(b, config, 10000).verdict == SyncTester::Verdict::Clean);
		CHECK(b.MatchesPlayed(0) >= 3); // rounds, KOs, restarts and match ends, crossed again and again
		CHECK(!b.soundRestored);
		CHECK_EQ(b.hudOverUndo, 0); // no load ever undid more than the timeline recorded
	}
	FakeSfxt b;
	SyncTester::Config config;
	config.mispredict = true;
	config.scheduleSeed = 77;
	config.compareImages = true;
	CHECK(RunSyncTest(b, config, 10000).verdict == SyncTester::Verdict::Clean);
}

// A store that forgets one extra: the voice getter hands out nothing, so E8 is never saved though a hit reads it.
// Caught at distance 1 on the first replayed hit, and named: the fighter whose health the replay got wrong.
void AForgottenExtraIsCaughtAndNamed() {
	FakeSfxt b;
	b.Engine().forgetVoice = true;
	SyncTester::Config config;
	config.distance = 1;
	const SyncTester::Report report = RunSyncTest(b, config, 2500);
	CHECK(report.verdict == SyncTester::Verdict::ReplayMismatch);
	CHECK_EQ(report.depth, 1);
	CHECK(report.detail.find("Chara::Detail::Actor") != std::string::npos);
}

// The lab's hunting mode: with the bytes kept, the two images of the same miss hold the fighter's bytes, and they differ.
void ItsBytesAreKeptWhenAsked() {
	FakeSfxt b;
	b.Engine().forgetVoice = true;
	b.Game().KeepImageBytes(true);
	SyncTester::Config config;
	config.distance = 1;
	CHECK(RunSyncTest(b, config, 2500).verdict == SyncTester::Verdict::ReplayMismatch);
	const std::vector<sfxt::battle::ImagePart> first = b.Game().Images().Parts(SyncTester::kSavedTag);
	const std::vector<sfxt::battle::ImagePart> replayed = b.Game().Images().Parts(SyncTester::kReplayedTag);
	CHECK(!first.empty() && first.size() == replayed.size());
	bool differing = false;
	for (std::size_t i = 0; i < first.size(); ++i) {
		CHECK(first[i].what == replayed[i].what && !first[i].bytes.empty());
		if (first[i].hash == replayed[i].hash) {
			CHECK(std::equal(first[i].bytes.begin(), first[i].bytes.end(), replayed[i].bytes.begin(), replayed[i].bytes.end()));
			continue;
		}
		differing = true;
		CHECK(std::string(first[i].what) == "Chara::Detail::Actor");
		CHECK(!std::equal(first[i].bytes.begin(), first[i].bytes.end(), replayed[i].bytes.begin(), replayed[i].bytes.end()));
	}
	CHECK(differing);
}

// A Rematch both chose over a finished battle posts the game's own Restart once, on the decision frame; a load that
// restores a frame before it re-arms the latch, so the replay of the decision posts it again. The continuation is a
// decided event on the result's rule: the room takes it only once the frame the Restart was posted at is confirmed, and
// once per restart. The frame's decision is made from its prompt words (netplay/RematchPrompt.hxx).
void TheRestartIsEdgeTriggeredAndSurvivesARollback() {
	FakeSfxt b;
	GameBattle& game = b.Game();
	Bind(b);
	for (int frame = 0; frame < 60; ++frame) Play(game, frame); // well into the fight, so a load is allowed
	CHECK(game.Save(0, 60));
	b.SetFinished(true);
	FrameInputs inputs = Scripted(61);
	for (sfxt::netplay::SfxtInput& machine : inputs.machine) machine.prompt = sf4e::rematch::ChoiceBit;
	const sfxt::netplay::BattleFrame frame =
		sfxt::netplay::BattleInputs(inputs, game.InputsIgnored(), sfxt::netplay::DecidedBy(inputs));
	game.Advance(frame, FramePass::Live);
	CHECK_EQ(b.RestartPosts(), 1);
	// The same two choices on the next frames: the edge holds, no second Restart and no second continuation.
	game.Advance(frame, FramePass::Live);
	game.Advance(frame, FramePass::Live);
	CHECK_EQ(b.RestartPosts(), 1);
	// GGPO has not confirmed the posting frame yet; a load at or before it takes the decision back.
	CHECK(!game.TakeConfirmedEvent(58));
	CHECK(game.Load(0));
	CHECK(!game.TakeConfirmedEvent(1000));
	// The replay of the frame posts it again, as the first time: one continuation for one restart, once.
	game.Advance(frame, FramePass::Live);
	CHECK_EQ(b.RestartPosts(), 2);
	CHECK(!game.TakeConfirmedEvent(58)); // the frame confirms one input before it (IsConfirmedCheckpoint)
	CHECK(game.TakeConfirmedEvent(59) == GameEvent{GameRestarted{60}});
	CHECK(!game.TakeConfirmedEvent(1000));
}

// The next game runs in the same battle: its first unfinished frame clears the latch, so its own WIN's Rematch posts its
// own Restart. A frame both chose on while the battle is still running posts nothing (no WIN to go on from).
void EachGameOfABattlePostsItsOwnRestart() {
	FakeSfxt b;
	GameBattle& game = b.Game();
	Bind(b);
	for (int frame = 0; frame < 60; ++frame) Play(game, frame);
	FrameInputs inputs = Scripted(61);
	for (sfxt::netplay::SfxtInput& machine : inputs.machine) machine.prompt = sf4e::rematch::ChoiceBit;
	const sfxt::netplay::BattleFrame chose =
		sfxt::netplay::BattleInputs(inputs, game.InputsIgnored(), sfxt::netplay::DecidedBy(inputs));
	game.Advance(chose, FramePass::Live);
	CHECK_EQ(b.RestartPosts(), 0);
	b.SetFinished(true);
	game.Advance(chose, FramePass::Live);
	CHECK_EQ(b.RestartPosts(), 1);
	b.SetFinished(false); // the next game runs
	game.Advance(chose, FramePass::Live);
	b.SetFinished(true);
	game.Advance(chose, FramePass::Live);
	CHECK_EQ(b.RestartPosts(), 2);
	game.Unbind();
}

// A room's next match binds a new battle: the last one's prompt and its decided Restart are not the new match's, so its
// first held result cannot be read as a continuation.
void ANewBattleStartsWithNoPromptAndNoRestart() {
	FakeSfxt b;
	GameBattle& game = b.Game();
	Bind(b);
	for (int frame = 0; frame < 60; ++frame) Play(game, frame);
	b.SetFinished(true);
	FrameInputs inputs = Scripted(61);
	for (sfxt::netplay::SfxtInput& machine : inputs.machine) machine.prompt = sf4e::rematch::ChoiceBit;
	game.Advance(sfxt::netplay::BattleInputs(inputs, game.InputsIgnored(), sfxt::netplay::DecidedBy(inputs)), FramePass::Live);
	CHECK(game.TakeConfirmedEvent(1000) == GameEvent{GameRestarted{60}}); // the first battle's continuation
	std::string why;
	CHECK(game.Bind(b.System(), kSeed, &why)); // the next match's battle, as the room's launch binds it
	CHECK(!game.TakeConfirmedEvent(100000));
	CHECK(!game.Prompt().Holding());
	game.Unbind();
}

} // namespace

int main() {
	SaveAndLoadRunEveryStepInTheFixedOrder();
	AFailedStepLatchesAndTheGameIsNeverCalledAgain();
	AFrameSavedOutsideFightIsNeverLoaded();
	InputsAreIgnoredOutsideARunningRoundOfFight();
	TheResultIsTakenOnlyFromAConfirmedFrame();
	TheSyncTestFindsNothingAtEveryDistance();
	AForgottenExtraIsCaughtAndNamed();
	ItsBytesAreKeptWhenAsked();
	TheRestartIsEdgeTriggeredAndSurvivesARollback();
	EachGameOfABattlePostsItsOwnRestart();
	ANewBattleStartsWithNoPromptAndNoRestart();
	std::puts("game_battle_test: ok");
	return 0;
}
