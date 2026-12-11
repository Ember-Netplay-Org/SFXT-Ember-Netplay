// LateInputs (src/netplay): a replay's late side is guessed as GGPO guesses a remote player (its last input in, held;
// no buttons before any), a guess its input then contradicts is the frame to load, a frame whose inputs the game ignores
// is never one, and the other side and the decisions always play as recorded. A replay seat (SessionSeat) refuses a late
// side it cannot play.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "netplay/LateInputs.hxx"
#include "netplay/SessionSeat.hxx"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

using sfxt::netplay::FrameRecord;
using sfxt::netplay::LateInputs;
using sfxt::netplay::LateSide;
using sfxt::netplay::ReplaySeat;

namespace {

// `frames` records whose P1 and P2 pads are what `p1` and `p2` give for the frame.
std::vector<FrameRecord> Record(int frames, const std::function<std::uint16_t(int)>& p1, const std::function<std::uint16_t(int)>& p2)
{
	std::vector<FrameRecord> record(static_cast<std::size_t>(frames));
	for (int frame = 0; frame < frames; ++frame) {
		FrameRecord& at = record[static_cast<std::size_t>(frame)];
		at.inputs.machine[0].pad[0] = p1(frame);
		at.inputs.machine[1].pad[0] = p2(frame);
		at.decisions.introSkip = frame == frames - 1;
	}
	return record;
}

struct Run {
	std::vector<int> rollbacks;           // the frames loaded, in order
	std::vector<FrameRecord> lastPlayed;  // each frame's record as it was last played
};

// The replay role's loop: each step takes what has arrived, loads and plays again from a wrong guess, then plays the
// newest frame. `ignored(frame)`: the game ignores that frame's inputs.
Run Play(const std::vector<FrameRecord>& record, LateSide late, const std::function<bool(int)>& ignored = [](int) { return false; })
{
	LateInputs inputs(record, late);
	Run run;
	run.lastPlayed.resize(record.size());
	for (int next = 0; next < static_cast<int>(record.size()); ++next) {
		if (const std::optional<int> wrong = inputs.Arrived(next)) {
			run.rollbacks.push_back(*wrong);
			for (int frame = *wrong; frame < next; ++frame) run.lastPlayed[static_cast<std::size_t>(frame)] = inputs.Play(frame, ignored(frame));
		}
		run.lastPlayed[static_cast<std::size_t>(next)] = inputs.Play(next, ignored(next));
	}
	return run;
}

} // namespace

TEST_CASE("on time, every frame plays as recorded and nothing is ever wrong")
{
	const std::vector<FrameRecord> record = Record(100, [](int f) { return std::uint16_t(f % 7); }, [](int f) { return std::uint16_t(f % 5); });
	LateInputs inputs(record, LateSide{});
	for (int next = 0; next < 100; ++next) {
		CHECK_FALSE(inputs.Arrived(next));
		CHECK(inputs.Known() == next);
		CHECK(inputs.Play(next, next % 3 == 0) == record[static_cast<std::size_t>(next)]);
	}
}

TEST_CASE("a late side that never presses anything is never mispredicted")
{
	const std::vector<FrameRecord> record = Record(100, [](int f) { return std::uint16_t(f % 7); }, [](int) { return std::uint16_t(0); });
	const Run run = Play(record, LateSide{1, 4});
	CHECK(run.rollbacks.empty());
	CHECK(run.lastPlayed == record);
}

TEST_CASE("the first frames are guessed with no buttons")
{
	const std::vector<FrameRecord> record = Record(10, [](int) { return std::uint16_t(0); }, [](int) { return std::uint16_t(5); });
	const Run run = Play(record, LateSide{1, 2});
	REQUIRE(run.rollbacks.size() == 1);
	CHECK(run.rollbacks[0] == 0); // frame 0's input arrives as frame 2 is about to play
}

TEST_CASE("a change of input is rolled back to once, at its frame, and the held guess holds after it")
{
	const std::vector<FrameRecord> record = Record(60, [](int) { return std::uint16_t(1); }, [](int f) { return std::uint16_t(f < 10 ? 0 : 7); });
	const Run run = Play(record, LateSide{1, 3});
	REQUIRE(run.rollbacks.size() == 1);
	CHECK(run.rollbacks[0] == 10);
	// The frames before the newest three were all played again on the true inputs at the end.
	for (int frame = 0; frame < 57; ++frame) CHECK(run.lastPlayed[static_cast<std::size_t>(frame)] == record[static_cast<std::size_t>(frame)]);
}

TEST_CASE("every change of a busy late side is a rollback, never deeper than its lateness")
{
	const std::vector<FrameRecord> record = Record(200, [](int) { return std::uint16_t(0); }, [](int f) { return std::uint16_t(f / 5); });
	LateInputs inputs(record, LateSide{1, 8});
	for (int next = 0; next < 200; ++next) {
		if (const std::optional<int> wrong = inputs.Arrived(next)) {
			CHECK(next - *wrong <= 8);
			for (int frame = *wrong; frame < next; ++frame) inputs.Play(frame, false);
		}
		inputs.Play(next, false);
	}
	CHECK(inputs.Known() == 191);
}

TEST_CASE("a frame whose inputs the game ignores is never a misprediction, and the guess holds across it")
{
	// P2 holds 3 from frame 10 on; the game ignores frames 20 to 22, so the record has no pads there.
	const auto ignored = [](int f) { return f >= 20 && f <= 22; };
	const std::vector<FrameRecord> record =
		Record(40, [](int) { return std::uint16_t(0); }, [&](int f) { return std::uint16_t(f >= 10 && !ignored(f) ? 3 : 0); });
	const Run run = Play(record, LateSide{1, 2}, ignored);
	REQUIRE(run.rollbacks.size() == 1);
	CHECK(run.rollbacks[0] == 10);
	// Played ahead of their inputs and never again, the ignored frames still got the record's empty pads, as a fighter's
	// frame zeroes them (BattleInputs), not the held guess.
	for (int frame = 20; frame <= 22; ++frame) CHECK(run.lastPlayed[static_cast<std::size_t>(frame)] == record[static_cast<std::size_t>(frame)]);
	// Taken as frames the game used, the record's empty pads there would be a release and a press again.
	CHECK(Play(record, LateSide{1, 2}).rollbacks == std::vector<int>{10, 20, 23});
}

TEST_CASE("P1 late: P1's pads are guessed, P2's and the decisions play as recorded")
{
	const std::vector<FrameRecord> record = Record(30, [](int f) { return std::uint16_t(f < 15 ? 0 : 9); }, [](int f) { return std::uint16_t(f); });
	LateInputs inputs(record, LateSide{0, 2});
	for (int next = 0; next < 17; ++next) {
		CHECK_FALSE(inputs.Arrived(next));
		inputs.Play(next, false);
	}
	CHECK(inputs.Arrived(17) == 15); // frame 15's press arrives as frame 17 is about to play
	const FrameRecord played = inputs.Play(17, false);
	CHECK(played.inputs.machine[0].pad[0] == 9); // the last in, held
	CHECK(played.inputs.machine[1].pad[0] == 17);
	CHECK(inputs.Play(29, false).decisions == record[29].decisions);
	CHECK(record[29].decisions.introSkip);
}

TEST_CASE("a replay seat refuses a late side it cannot play")
{
	const std::vector<FrameRecord> record = Record(10, [](int) { return std::uint16_t(0); }, [](int) { return std::uint16_t(0); });
	const auto refusal = [&](LateSide late, const std::vector<FrameRecord>& frames) {
		return sfxt::netplay::Refusal(ReplaySeat{frames, late}).value_or("");
	};
	CHECK(refusal(LateSide{1, 8}, record).empty());
	CHECK(refusal(LateSide{0, 0}, record).empty()); // on time
	CHECK(refusal(LateSide{1, 9}, record) == "a late side's inputs come 0 to 8 frames late");
	CHECK(refusal(LateSide{1, -1}, record) == "a late side's inputs come 0 to 8 frames late");
	CHECK(refusal(LateSide{2, 3}, record) == "a late side is P1 or P2");
	CHECK(refusal(LateSide{-1, 3}, record) == "a late side is P1 or P2");
	std::vector<FrameRecord> pairs = record;
	for (FrameRecord& frame : pairs) frame.inputs.machines = sfxt::netplay::kMaxMachines;
	CHECK(refusal(LateSide{1, 3}, pairs) == "a late side plays a 1v1's replay");
	CHECK(refusal(LateSide{1, 0}, pairs).empty()); // a table of pairs' replay plays on time
}