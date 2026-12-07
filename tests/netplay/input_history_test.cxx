// InputHistory (src/netplay): a frame as it was played is final only once confirmed, a rollback's new play of a frame
// replaces the old one until then, a final frame never changes, and a reader that falls more than the ring behind reads
// null rather than another frame's record.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "netplay/InputHistory.hxx"

using sfxt::netplay::FrameInputs;
using sfxt::netplay::FrameRecord;
using sfxt::netplay::InputHistory;

namespace {

FrameRecord Pads(std::uint16_t p1, std::uint16_t p2)
{
	FrameRecord frame;
	frame.inputs.machine[0].pad[0] = p1;
	frame.inputs.machine[1].pad[0] = p2;
	return frame;
}

} // namespace

TEST_CASE("a frame is final once played and confirmed")
{
	InputHistory history;
	CHECK(history.Final() == 0);
	CHECK(history.At(0) == nullptr);
	history.Played(0, Pads(1, 2));
	CHECK(history.At(0) == nullptr); // played, not confirmed
	history.Confirm(1);
	CHECK(history.Final() == 1);
	REQUIRE(history.At(0) != nullptr);
	CHECK(*history.At(0) == Pads(1, 2));
}

TEST_CASE("a confirmation past the frames played makes only the played ones final")
{
	InputHistory history;
	history.Played(0, Pads(1, 0));
	history.Played(1, Pads(2, 0));
	history.Confirm(10);
	CHECK(history.Final() == 2);
	CHECK(history.At(2) == nullptr);
	history.Played(2, Pads(3, 0));
	history.Confirm(10);
	CHECK(history.Final() == 3);
	history.Confirm(1); // never goes back
	CHECK(history.Final() == 3);
}

TEST_CASE("a rollback's new play of a frame replaces the guess")
{
	InputHistory history;
	for (int frame = 0; frame < 5; ++frame) history.Played(frame, Pads(7, 0)); // P2's input guessed as 0
	history.Confirm(2);
	// GGPO goes back to frame 2 with P2's real input and plays 2..4 again.
	for (int frame = 2; frame < 5; ++frame) history.Played(frame, Pads(7, 9));
	history.Confirm(5);
	CHECK(*history.At(1) == Pads(7, 0));
	for (int frame = 2; frame < 5; ++frame) CHECK(*history.At(frame) == Pads(7, 9));
	CHECK(history.Refused() == 0);
}

TEST_CASE("a final frame never changes, and no frame is skipped")
{
	InputHistory history;
	history.Played(0, Pads(1, 1));
	history.Confirm(1);
	history.Played(0, Pads(2, 2)); // final already
	history.Played(5, Pads(3, 3)); // past the next frame (1)
	CHECK(history.Refused() == 2);
	CHECK(*history.At(0) == Pads(1, 1));
	history.Played(1, Pads(4, 4));
	history.Confirm(10);
	CHECK(history.Final() == 2);
}

TEST_CASE("a frame the ring has dropped reads null")
{
	InputHistory history;
	const int frames = InputHistory::kFrames + 10;
	for (int frame = 0; frame < frames; ++frame) history.Played(frame, Pads(static_cast<std::uint16_t>(frame), 0));
	history.Confirm(frames);
	CHECK(history.At(9) == nullptr);
	REQUIRE(history.At(10) != nullptr);
	CHECK(history.At(10)->inputs.machine[0].pad[0] == 10);
	CHECK(history.At(frames - 1)->inputs.machine[0].pad[0] == frames - 1);
}

TEST_CASE("a rollback deeper than the ring is refused, not written over a newer frame")
{
	InputHistory history;
	const int frames = InputHistory::kFrames + 20;
	for (int frame = 0; frame < frames; ++frame) history.Played(frame, Pads(static_cast<std::uint16_t>(frame), 0));
	history.Played(5, Pads(0xEEEE, 0)); // the ring's slot 5 holds frame kFrames + 5 now
	CHECK(history.Refused() == 1);
	history.Confirm(frames);
	CHECK(history.At(InputHistory::kFrames + 5)->inputs.machine[0].pad[0] == InputHistory::kFrames + 5);
}
