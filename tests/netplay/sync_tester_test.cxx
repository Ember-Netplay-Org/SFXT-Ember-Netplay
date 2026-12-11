// SyncTester (src/netplay/SyncTester.hxx), rung R1 (a) of docs/design/EMBER_ROLLBACK_CORE.md section 7: a correct game
// passes at every depth, a game with a broken save is caught and named by region, and the schedule is repeatable.

#include "MockBattle.hxx"
#include "netplay/RematchPrompt.hxx"
#include "netplay/SyncTester.hxx"

#include "test_support.hxx"

#include <cstdint>
#include <string>
#include <vector>

using namespace sfxt::netplay;
using namespace sfxt::netplay::testbed;

namespace {

constexpr int kFrames = 10000;

// What the players press on a frame: a fixed script that closes in and trades punches, so the mock's fights have hits,
// KOs, breaks and new rounds in a few thousand frames.
FrameInputs ScriptedInputs(int frame)
{
	FrameInputs inputs;
	for (int machine = 0; machine < kMaxMachines; ++machine) {
		std::uint32_t mix = 0x9e3779b9u ^ static_cast<std::uint32_t>(frame) * 2654435761u ^ (machine + 1) * 40503u;
		mix ^= mix >> 15;
		mix *= 2246822519u;
		mix ^= mix >> 13;
		const std::uint32_t roll = mix % 100;
		std::uint16_t pad = 0;
		if (roll < 60) pad = kForward;
		else if (roll < 70) pad = kBack;
		else if (roll < 75) pad = kUp;
		else if (roll < 90) pad = kPunch;
		inputs.machine[static_cast<std::size_t>(machine)].pad[0] = pad;
	}
	return inputs;
}

// Nobody presses anything.
FrameInputs QuietInputs(int) { return {}; }

// Plays up to `frames` frames; the frames played, fewer when the tester stopped.
int Play(SyncTester& tester, int frames, FrameInputs (*inputs)(int frame) = ScriptedInputs)
{
	int played = 0;
	while (played < frames && tester.Step(inputs(tester.Frame()))) ++played;
	return played;
}

bool Names(const SyncTester::Report& report, const char* region)
{
	return report.detail.rfind(region, 0) == 0 || report.detail.find(std::string(" ") + region) != std::string::npos;
}

// A game whose state is a running total, with one latch outside its save that a punch sets and nothing undoes: the
// shape of a round flow that reacts to a KO on guessed inputs. Replays with the inputs the frames were played with never
// punch, so only a wrong timeline sets the latch.
class LatchGame final : public BattleGame {
public:
	explicit LatchGame(bool ignoreInputs = false) : ignoreInputs_(ignoreInputs) {}

	std::string_view BuildId() const override { return "latchgame-1"; }
	bool PrepareSlots(int slots, std::string*) override
	{
		slots_.assign(static_cast<std::size_t>(slots), State{});
		return true;
	}
	bool Save(int slot, int) override
	{
		slots_.at(static_cast<std::size_t>(slot)) = live_;
		return true;
	}
	bool Load(int slot) override
	{
		live_ = slots_.at(static_cast<std::size_t>(slot));
		return true;
	}
	void Advance(const BattleFrame& frame, FramePass) override
	{
		if (frame.inputs.machine[0].pad[0] & kPunch) latch_ = 1;
		live_.total += 1 + latch_;
		++live_.frame;
	}
	bool InputsIgnored() const override { return ignoreInputs_; }
	std::uint64_t HashSlot(int slot, HashScope) const override
	{
		const State& state = slots_.at(static_cast<std::size_t>(slot));
		return (static_cast<std::uint64_t>(state.frame) << 32) ^ static_cast<std::uint64_t>(state.total);
	}
	void AfterFrame() override {}
	const char* StateFailure() const override { return nullptr; }
	std::string DescribeDifference(int, int) const override { return "total"; }

private:
	struct State {
		std::int32_t frame = 0;
		std::int32_t total = 0;
	};
	bool ignoreInputs_;
	State live_;
	std::int32_t latch_ = 0; // outside the save
	std::vector<State> slots_;
};

// The correct mock stays clean at every depth, on a fixed schedule, over thousands of frames with KOs, breaks and new
// rounds; no frame is handed pads it should ignore.
void CorrectGamePassesEveryDistance()
{
	for (int distance = 1; distance <= SyncTester::kMaxDistance; ++distance) {
		MockBattle mock;
		SyncTester tester(mock, {.distance = distance});
		CHECK_EQ(Play(tester, kFrames), kFrames);
		CHECK(tester.FirstMismatch().verdict == SyncTester::Verdict::Clean);
		CHECK_EQ(tester.Statistics().deepest, distance);
		CHECK(tester.Statistics().compared >= static_cast<std::uint64_t>(kFrames / 4)); // the fighting frames are checked
		int counted = 0;
		for (const int checks : tester.Statistics().checksAt) counted += checks;
		CHECK_EQ(counted, tester.Statistics().checks);
		CHECK(tester.Statistics().checksAt[static_cast<std::size_t>(distance)] > 0);
		CHECK_EQ(mock.InputViolations(), 0);
		CHECK(mock.RoundsWon(0) + mock.RoundsWon(1) >= 3); // the run reached KOs and later rounds
	}
}

// Distance 0, the lab's reference run: every frame played and saved, nothing restored.
void DistanceZeroChecksNothing()
{
	MockBattle mock;
	SyncTester tester(mock, {.distance = 0});
	CHECK_EQ(Play(tester, kFrames), kFrames);
	CHECK(tester.FirstMismatch().verdict == SyncTester::Verdict::Clean);
	CHECK_EQ(tester.Statistics().checks, 0);
	CHECK_EQ(tester.Statistics().compared, std::uint64_t{0});
	CHECK(mock.RoundsWon(0) + mock.RoundsWon(1) >= 3);
}

// Rollbacks come at random spacing and depth, as a network's do, and the correct mock still never differs, with and
// without wrong guesses played first.
void CorrectGamePassesRandomSchedules()
{
	for (bool mispredict : {false, true}) {
		MockBattle mock;
		SyncTester tester(mock, {.distance = 8, .scheduleSeed = 12345, .mispredict = mispredict});
		CHECK_EQ(Play(tester, kFrames), kFrames);
		CHECK(tester.FirstMismatch().verdict == SyncTester::Verdict::Clean);
		CHECK_EQ(tester.Statistics().deepest, 8);
		CHECK(tester.Statistics().checks > kFrames / 8);
		CHECK_EQ(mock.InputViolations(), 0);
	}
}

// Four machines (a 2v2, EMBER_2V2.md): every depth, a random schedule and mispredicted stretches stay clean, and the
// machines past the first two do play (their fighters' duel changes the outcome).
FrameInputs FourMachineInputs(int frame)
{
	FrameInputs inputs = ScriptedInputs(frame);
	inputs.machines = kMaxMachines;
	return inputs;
}

void FourMachinesPassEveryDistance()
{
	for (int distance = 1; distance <= SyncTester::kMaxDistance; ++distance) {
		MockBattle mock;
		SyncTester tester(mock, {.distance = distance});
		CHECK_EQ(Play(tester, kFrames, FourMachineInputs), kFrames);
		CHECK(tester.FirstMismatch().verdict == SyncTester::Verdict::Clean);
		CHECK_EQ(tester.Statistics().deepest, distance);
		CHECK_EQ(mock.InputViolations(), 0);
		CHECK(mock.RoundsWon(0) + mock.RoundsWon(1) >= 3);
	}
	for (bool mispredict : {false, true}) {
		MockBattle mock;
		SyncTester tester(mock, {.distance = 8, .scheduleSeed = 777, .mispredict = mispredict});
		CHECK_EQ(Play(tester, kFrames, FourMachineInputs), kFrames);
		CHECK(tester.FirstMismatch().verdict == SyncTester::Verdict::Clean);
	}
	MockBattle two, four;
	SyncTester twoTester(two, {.distance = 0}), fourTester(four, {.distance = 0});
	CHECK_EQ(Play(twoTester, 2000), 2000);
	CHECK_EQ(Play(fourTester, 2000, FourMachineInputs), 2000);
	CHECK(two.LiveHash(HashScope::Local) != four.LiveHash(HashScope::Local));
}

// The same seed plays the same schedule: the game sees the same saves, loads and frames. Another seed does not.
void ScheduleRepeatsWithItsSeed()
{
	auto run = [](std::uint32_t seed) {
		MockBattle mock;
		SyncTester tester(mock, {.distance = 8, .scheduleSeed = seed});
		CHECK_EQ(Play(tester, 3000), 3000);
		return std::vector<int>{tester.Statistics().checks, static_cast<int>(tester.Statistics().compared),
			mock.CallCount().saves, mock.CallCount().loads, mock.CallCount().advances};
	};
	CHECK(run(99) == run(99));
	CHECK(run(99) != run(100));
}

// A value the simulation reads and writes that no save holds: the first replayed hit deals other damage.
void FindsStateOutsideTheSaveAtDistanceOne()
{
	MockBattle mock(kBugStateOutsideSave);
	SyncTester tester(mock, {.distance = 1});
	CHECK(Play(tester, kFrames) < kFrames);
	const SyncTester::Report& report = tester.FirstMismatch();
	CHECK(report.verdict == SyncTester::Verdict::ReplayMismatch);
	CHECK_EQ(report.depth, 1);
	CHECK(Names(report, "world"));
	CHECK(!tester.Step(ScriptedInputs(tester.Frame()))); // stopped for good
	CHECK_EQ(tester.FirstMismatch().frame, report.frame);
}

// The simulation reads something that is neither state nor input.
void FindsANonInputReadAtDistanceOne()
{
	MockBattle mock(kBugReadsNonInput);
	SyncTester tester(mock, {.distance = 1});
	CHECK(Play(tester, kFrames) < kFrames);
	CHECK(tester.FirstMismatch().verdict == SyncTester::Verdict::ReplayMismatch);
	CHECK_EQ(tester.FirstMismatch().depth, 1);
	CHECK(Names(tester.FirstMismatch(), "world"));
}

// A round flow the save does not hold is outside the mock's hash too, so hashes cannot see it: only the image
// comparison, which names the region, does. It latches in the frames after a KO, which ignore inputs and so are never
// restored to (distance 1 never sees it); a rollback from before the KO that ends after the latch does.
void FindsAFlowOutsideTheSaveOnlyByComparingImages()
{
	{
		MockBattle mock(kBugFlowOutsideSave);
		SyncTester tester(mock, {.distance = 8});
		CHECK_EQ(Play(tester, kFrames), kFrames);
	}
	MockBattle mock(kBugFlowOutsideSave);
	SyncTester tester(mock, {.distance = 8, .compareImages = true});
	CHECK(Play(tester, kFrames) < kFrames);
	CHECK(tester.FirstMismatch().verdict == SyncTester::Verdict::RestoreMismatch);
	CHECK(Names(tester.FirstMismatch(), "flow"));
}

// What differs only between two processes (a heap address, a clock in a hashed region) is invisible in one: the
// two-session tests (R1 b) own those.
void CannotSeeWhatOnlyPeersSee()
{
	for (unsigned bug : {kBugUnmaskedPointer, kBugUnmaskedClock}) {
		MockBattle mock(bug);
		SyncTester tester(mock, {.distance = 8, .scheduleSeed = 3, .mispredict = true, .compareImages = true});
		CHECK_EQ(Play(tester, 3000), 3000);
	}
}

// State a wrong timeline leaves outside the save does not show when frames replay with their own inputs, and does when
// the stretch is first played with wrong ones.
void MispredictModeFindsWhatOnlyChangedInputsShow()
{
	{
		LatchGame game;
		SyncTester tester(game, {.distance = 4});
		CHECK_EQ(Play(tester, 500, QuietInputs), 500);
	}
	LatchGame game;
	SyncTester tester(game, {.distance = 4, .mispredict = true});
	CHECK(Play(tester, 500, QuietInputs) < 500);
	CHECK(tester.FirstMismatch().verdict == SyncTester::Verdict::ReplayMismatch);
	CHECK(Names(tester.FirstMismatch(), "total"));
}

// Both machines on the rematch prompt from frame 1,000; machine 1 lets go at 1,200 (its time ran out). The mispredicted
// stretches play the gates with the other answers (asked chooses, chosen lets go), so the wrong timeline ends the hold,
// which restarts the mock's round, and the replay on the true words decides each gate again: held, then over, never
// ended, and the replay still matches the first play.
FrameInputs OnThePrompt(int frame)
{
	FrameInputs inputs = ScriptedInputs(frame);
	if (frame >= 1000) inputs.machine[0].prompt = sf4e::rematch::AskingBit;
	if (frame >= 1000 && frame < 1200) inputs.machine[1].prompt = sf4e::rematch::AskingBit;
	return inputs;
}

void ReplaysAGateWithItsTrueWords()
{
	MockBattle mock;
	SyncTester tester(mock, {.distance = 8, .scheduleSeed = 4242, .mispredict = true});
	CHECK_EQ(Play(tester, 2000, OnThePrompt), 2000);
	CHECK(tester.FirstMismatch().verdict == SyncTester::Verdict::Clean);
	CHECK_EQ(mock.RematchHolds().live, 1200 - 1020);
	CHECK(mock.RematchEnds().first >= 1000); // a mispredicted stretch ended the hold
	CHECK_EQ(mock.RematchEnds().live, 0);     // the true words never did
}

// A game whose frames all ignore the inputs is never restored to, so there is nothing to check.
void NeverRestoresToAnIgnoredFrame()
{
	LatchGame game(/*ignoreInputs=*/true);
	SyncTester tester(game, {.distance = 8, .scheduleSeed = 5});
	CHECK_EQ(Play(tester, 1000, QuietInputs), 1000);
	CHECK_EQ(tester.Statistics().checks, 0);
}

// A refused save, a failed restore and refused slots stop the test with the game's own reason.
void StopsWithTheGamesReasonWhenItFails()
{
	{
		MockBattle mock;
		mock.RefuseSaveOf(5);
		SyncTester tester(mock, {.distance = 2});
		CHECK(Play(tester, 100) < 100);
		CHECK(tester.FirstMismatch().verdict == SyncTester::Verdict::GameFailure);
		CHECK_EQ(tester.FirstMismatch().frame, 5);
		CHECK_EQ(tester.FirstMismatch().detail, std::string(MockBattle::kSaveRefused));
	}
	{
		MockBattle mock;
		mock.FailLoadAfter(20);
		SyncTester tester(mock, {.distance = 2});
		CHECK(Play(tester, 100) < 100);
		CHECK(tester.FirstMismatch().verdict == SyncTester::Verdict::GameFailure);
		CHECK_EQ(tester.FirstMismatch().detail, std::string(MockBattle::kLoadFailed));
	}
}

} // namespace

int main()
{
	CorrectGamePassesEveryDistance();
	DistanceZeroChecksNothing();
	CorrectGamePassesRandomSchedules();
	FourMachinesPassEveryDistance();
	ScheduleRepeatsWithItsSeed();
	FindsStateOutsideTheSaveAtDistanceOne();
	FindsANonInputReadAtDistanceOne();
	FindsAFlowOutsideTheSaveOnlyByComparingImages();
	CannotSeeWhatOnlyPeersSee();
	MispredictModeFindsWhatOnlyChangedInputsShow();
	ReplaysAGateWithItsTrueWords();
	NeverRestoresToAnIgnoredFrame();
	StopsWithTheGamesReasonWhenItFails();
	std::puts("sync_tester_test: ok");
	return 0;
}
