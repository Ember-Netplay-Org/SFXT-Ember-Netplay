// GameBattle (src/battle/GameBattle.hxx) over the fake SFxT battle (FakeSfxt.hxx): the save and load steps in the fixed
// order, a failing step latched with no game call after it, the ignored-input frames, the result taken from a confirmed
// frame only; and the synctest (netplay::SyncTester, distances 1 to 8, random schedules and mispredictions) over the
// whole stack, clean on a correct battle, and catching and naming a store that forgets one extra (with the lab's kept
// bytes, the bytes too); and the latest checkpoints' images a desync report reads.

#include <algorithm>
#include <cstdio>
#include <utility>
#include <string>
#include <vector>

#include "FakeSfxt.hxx"
#include "game/battle/TeamGauge.hxx"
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
	game.Advance(sfxt::netplay::BattleInputs(Scripted(frame), game.InputsIgnored(), sfxt::netplay::DecidedBy(Scripted(frame), sfxt::netplay::Scene::None)),
		FramePass::Live);
}

void SparseReplayRewindsRespectHudHistory() {
	FakeSfxt b;
	GameBattle& game = b.Game();
	Bind(b);
	CHECK(game.Save(0, 0));
	const int anchor = FakeSfxt::kIntroFrames;
	for (int i = 0; i < anchor; ++i) Play(game, i);
	CHECK(game.CaptureReplay(anchor, true));
	const auto clock = b.Clock();
	// A long rewind followed by a short retry uses the same clean anchor.
	for (int distance : {35, 3}) {
		for (int i = 0; i < distance; ++i) {
			Play(game, anchor + i);
			CHECK(game.CaptureReplay(anchor + i + 1, false));
			game.BetweenReplayFrames(); // no movie in a headless battle
		}
		CHECK(!game.RestoreReplay(anchor - 1));
		CHECK_EQ(b.HudHistory(), 2); // a missed seek must not commit the pending tail
		CHECK(game.RestoreReplay(anchor) == anchor);
		CHECK_EQ(b.Clock(), clock);
		CHECK_EQ(b.HudHistory(), 2);
	}
	// The unrecorded last frame needs an undo entry too: 29 newer saves
	// plus that tail leave no history from which to restore the anchor.
	for (int i = 1; i <= 30; ++i) {
		Play(game, anchor + i - 1);
		if (i < 30) CHECK(game.Save(1, anchor + i));
	}
	CHECK(!game.RestoreReplay(anchor));
	CHECK(!game.Failure());
	CHECK_EQ(b.hudOverUndo, 0);
	game.Unbind();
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
	CHECK(!game.RestoreReplay(0));
	game.Advance(sfxt::netplay::BattleInputs(Scripted(frame), false, sfxt::netplay::DecidedBy(Scripted(frame), sfxt::netplay::Scene::None)), FramePass::Live);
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
void SkipOnlyTheRequestedDemo() {
	using sfxt::netplay::Scene;
	FakeSfxt b;
	GameBattle& game = b.Game();
	CHECK(game.SkippableScene() == Scene::None);
	Bind(b);
	CHECK(game.SkippableScene() == Scene::None); // Fight with no running round isn't itself an intro
	b.AskForTheIntro();
	Play(game, 0);
	CHECK(game.SkippableScene() == Scene::Intro);
	b.AskForTheFloorChange();
	Play(game, 1);
	CHECK(game.SkippableScene() == Scene::Floor);
	b.AskForTheWin();
	Play(game, 2);
	CHECK(game.SkippableScene() == Scene::None);
	game.Unbind();
}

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

// The latest checkpoints' saves are kept as HashCheckpoint read them, bytes and all, each part tagged with the hash's part
// it folds into; a save of a checkpoint frame again replaces its own image, and past kImages the oldest goes.
void TheCheckpointImagesKeepTheLatestSaves() {
	using sfxt::battle::CheckpointImages;
	FakeSfxt b;
	Bind(b);
	GameBattle& game = b.Game();
	constexpr int kLast = 30 * static_cast<int>(CheckpointImages::kImages + 2);
	int lastSlot = 0;
	for (int frame = 0; frame < kLast;) {
		Play(game, frame++);
		lastSlot = frame % 10;
		CHECK(game.Save(lastSlot, frame));
		if (frame % 30 == 0) game.HashCheckpoint(lastSlot);
	}
	const CheckpointImages& kept = game.CheckpointImagesKept();
	CHECK(kept.Parts(30).empty() && kept.Parts(60).empty());
	const std::vector<sfxt::battle::ImagePart> last = kept.Parts(kLast);
	CHECK(!last.empty());
	std::size_t withBytes = 0;
	bool stream = false;
	for (const sfxt::battle::ImagePart& part : last) {
		// A memento, a region or the sim stream carries its part's name; a class's vectors part starts with it.
		CHECK(std::string(part.what).rfind(game.CheckpointPartName(part.part), 0) == 0);
		stream = stream || std::string(part.what) == "sim stream";
		withBytes += part.bytes.empty() ? 0 : 1;
		CHECK(!part.cut);
	}
	CHECK(stream && withBytes > 1);
	game.HashCheckpoint(lastSlot); // the same frame again: its own image, none other goes
	CHECK(!kept.Parts(90).empty() && kept.Parts(kLast).size() == last.size());

	// The session closes: every image forgotten and its room given back; the measure stays for the battle's end line,
	// and the next session starts it afresh.
	const std::size_t largest = kept.Largest();
	CHECK(largest > 0);
	game.ReleaseSlots();
	CHECK(kept.Parts(kLast).empty() && kept.Largest() == largest);
	std::string why;
	CHECK(game.PrepareSlots(10, &why));
	CHECK(kept.Largest() == 0);

	// An image whose room is too small for the save: the parts past it keep no bytes and are marked cut.
	sfxt::battle::SaveImage small = game.NewImage(64);
	small.Reserve(true);
	small.Begin(true);
	game.HashSlotParts(lastSlot, sfxt::netplay::HashScope::Peers, &small);
	std::size_t cut = 0;
	for (const sfxt::battle::ImagePart& part : small.Parts()) {
		CHECK(!(part.cut && !part.bytes.empty()));
		cut += part.cut ? 1 : 0;
	}
	CHECK(cut > 0 && small.BytesKept() <= 64);
	CHECK(small.BytesHeld() >= 64);
	small.Release(); // the room really goes (an `= {}` would keep it)
	CHECK(small.BytesHeld() == 0 && small.Parts().empty());
}

// Plays the scripted fight from `frame`, saving every frame as a session does, until the next match is counted; then the
// flow asks for the WIN and one frame plays over it. Returns the next frame to play.
int PlayToTheWin(FakeSfxt& b, GameBattle& game, int frame) {
	const int played = b.MatchesPlayed(0);
	while (b.MatchesPlayed(0) == played) {
		Play(game, frame++);
		CHECK(game.Save(frame % 10, frame));
		CHECK(frame < 20000);
	}
	b.AskForTheWin();
	Play(game, frame++);
	CHECK(game.Save(frame % 10, frame));
	return frame;
}

// A frame whose prompt words carry both fighters' Rematch.
sfxt::netplay::BattleFrame BothChose(const GameBattle& game, int frame) {
	FrameInputs inputs = Scripted(frame);
	for (sfxt::netplay::SfxtInput& machine : inputs.machine) machine.prompt = sf4e::rematch::ChoiceBit;
	return sfxt::netplay::BattleInputs(inputs, game.InputsIgnored(), sfxt::netplay::DecidedBy(inputs, sfxt::netplay::Scene::None));
}

// A Rematch both chose over the WIN posts the game's own Restart at once, on the decision frame (not at the battle's end
// after the WIN and the outro, 2026-12-07), and once: the fake's flow still asks for the WIN on the frames after it, as
// the game's may, and they do not raise it again. Both choosing before any WIN posts nothing. The continuation is a
// decided event on the result's rule: the room takes it after the game's result, once its own frame is confirmed.
void TheRestartIsPostedFromTheWinOnce() {
	FakeSfxt b;
	GameBattle& game = b.Game();
	Bind(b);
	game.Advance(BothChose(game, 0), FramePass::Live); // the intro: no WIN to go on from
	CHECK_EQ(b.RestartPosts(), 0);
	int frame = PlayToTheWin(b, game, 1);
	CHECK(game.ResultScreenUp());
	const int posted = frame;
	game.Advance(BothChose(game, frame++), FramePass::Live);
	CHECK_EQ(b.RestartPosts(), 1);
	CHECK(!game.ResultScreenUp());
	game.Advance(BothChose(game, frame++), FramePass::Live);
	game.Advance(BothChose(game, frame++), FramePass::Live);
	CHECK_EQ(b.RestartPosts(), 1);
	// The WIN is outside the fight, where the frames' inputs are ignored: no rollback lands on it, so its Restart is never
	// posted twice from a replay (InPlaceGames::Loaded still undoes one, should a load ever reach that far).
	CHECK(!game.Loadable());
	const std::optional<GameEvent> result = game.TakeConfirmedEvent(posted - 2);
	CHECK((result && std::holds_alternative<BattleResult>(*result)));
	CHECK(!game.TakeConfirmedEvent(posted - 2)); // the frame confirms one input before it (IsConfirmedCheckpoint)
	CHECK(game.TakeConfirmedEvent(posted - 1) == GameEvent{GameRestarted{posted}});
	CHECK(!game.TakeConfirmedEvent(100000));
	game.Unbind();
}

// The next game runs in the same battle and shows its own WIN over its own counted result: its Rematch posts its own
// Restart.
void EachGameOfABattlePostsItsOwnRestart() {
	FakeSfxt b;
	GameBattle& game = b.Game();
	Bind(b);
	int frame = PlayToTheWin(b, game, 0);
	game.Advance(BothChose(game, frame++), FramePass::Live);
	CHECK_EQ(b.RestartPosts(), 1);
	frame = PlayToTheWin(b, game, frame);
	CHECK(game.ResultScreenUp());
	game.Advance(BothChose(game, frame++), FramePass::Live);
	CHECK_EQ(b.RestartPosts(), 2);
	game.Unbind();
}

// A room's next match binds a new battle: the last one's prompt, WIN and decided Restart are not the new match's, so its
// first held result cannot be read as a continuation.
void ANewBattleStartsWithNoPromptAndNoRestart() {
	FakeSfxt b;
	GameBattle& game = b.Game();
	Bind(b);
	const int posted = PlayToTheWin(b, game, 0);
	game.Advance(BothChose(game, posted), FramePass::Live);
	CHECK_EQ(b.RestartPosts(), 1);
	std::string why;
	CHECK(game.Bind(b.System(), kSeed, &why)); // the next match's battle, as the room's launch binds it
	CHECK(!game.TakeConfirmedEvent(100000));
	CHECK(!game.Prompt().Holding());
	CHECK(!game.ResultScreenUp());
	game.Unbind();
}

// CoopTraining and explicit full-gauge (SFXT_LAB_GAUGE=full) share GameBattle's gauge policy and refill Cross Gauge
// only on playable (readsInputs) frames; identity mapping with 2 inputs keeps native slot 2 neutral.
void CoopAndExplicitFullGaugeRefillOnlyOnPlayableFrames() {
	using sfxt::battle::DirectorSlots;
	using sfxt::battle::GaugePolicy;
	using sfxt::game::Lineup;
	using namespace sfxt::game::gauge;

	CHECK(GameBattle::GaugePolicyOf(Lineup::CoopTraining) == GaugePolicy::Full);
	for (const Lineup other : {Lineup::Singles, Lineup::Scramble, Lineup::Tag, Lineup::DuoVsSolo})
		CHECK(GameBattle::GaugePolicyOf(other) == GaugePolicy::Standard);

	{
		FakeSfxt b;
		b.AttachTeamGauges(3 * kBar);
		GameBattle& game = b.Game();
		Bind(b);
		game.ConfigureLineup(Lineup::CoopTraining);
		int frame = 0;
		while (!b.RoundRunning()) {
			CHECK(game.InputsIgnored());
			Play(game, frame++);
			CHECK_EQ(b.TeamGauge(0), 0);
			CHECK_EQ(b.TeamGauge(1), 0);
		}
		CHECK(!game.InputsIgnored());
		Play(game, frame++);
		CHECK_EQ(b.TeamGauge(0), 3 * kBar);
		CHECK_EQ(b.TeamGauge(1), 3 * kBar);
		b.SetTeamGauge(0, 0);
		b.SetTeamGauge(1, kBar);
		Play(game, frame++);
		CHECK_EQ(b.TeamGauge(0), 3 * kBar);
		CHECK_EQ(b.TeamGauge(1), 3 * kBar);
		while (b.RoundRunning()) Play(game, frame++);
		CHECK(game.InputsIgnored());
		b.SetTeamGauge(0, 0);
		b.SetTeamGauge(1, 0);
		Play(game, frame++);
		CHECK_EQ(b.TeamGauge(0), 0);
		CHECK_EQ(b.TeamGauge(1), 0);
		game.Unbind();
	}
	{
		FakeSfxt b;
		b.AttachTeamGauges(3 * kBar);
		GameBattle& game = b.Game();
		Bind(b);
		game.ConfigureLineup(Lineup::Singles);
		int frame = 0;
		while (!b.RoundRunning()) Play(game, frame++);
		Play(game, frame++);
		CHECK_EQ(b.TeamGauge(0), 0);
		CHECK_EQ(b.TeamGauge(1), 0);
		game.Unbind();
	}
	{
		FakeSfxt b;
		b.AttachTeamGauges(2 * kBar);
		GameBattle& game = b.Game();
		Bind(b);
		game.Configure(DirectorSlots::Identity(), GaugePolicy::Full);
		FrameInputs inputs;
		inputs.machines = 2;
		inputs.machine[0].pad[0] = 0x11;
		inputs.machine[1].pad[0] = 0x22;
		inputs.machine[2].pad[0] = 0x44; // stale slot 2 stays neutral dummy
		const sfxt::game::SlotPads pads = game.PadsFor(inputs);
		CHECK((pads.pad == std::array<std::uint16_t, 4>{0x11, 0x22, 0, 0}));
		int frame = 0;
		while (!b.RoundRunning()) {
			Play(game, frame++);
			CHECK_EQ(b.TeamGauge(0), 0);
		}
		Play(game, frame++);
		CHECK_EQ(b.TeamGauge(0), 2 * kBar);
		CHECK_EQ(b.TeamGauge(1), 2 * kBar);
		game.Unbind();
	}
}

} // namespace

int main() {
	SaveAndLoadRunEveryStepInTheFixedOrder();
	SparseReplayRewindsRespectHudHistory();
	AFailedStepLatchesAndTheGameIsNeverCalledAgain();
	AFrameSavedOutsideFightIsNeverLoaded();
	SkipOnlyTheRequestedDemo();
	InputsAreIgnoredOutsideARunningRoundOfFight();
	TheResultIsTakenOnlyFromAConfirmedFrame();
	TheSyncTestFindsNothingAtEveryDistance();
	AForgottenExtraIsCaughtAndNamed();
	ItsBytesAreKeptWhenAsked();
	TheCheckpointImagesKeepTheLatestSaves();
	TheRestartIsPostedFromTheWinOnce();
	EachGameOfABattlePostsItsOwnRestart();
	ANewBattleStartsWithNoPromptAndNoRestart();
	CoopAndExplicitFullGaugeRefillOnlyOnPlayableFrames();
	std::puts("game_battle_test: ok");
	return 0;
}
