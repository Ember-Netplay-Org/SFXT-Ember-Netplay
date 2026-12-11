#pragma once

// The inputs a replay's session plays (ReplaySeat::late; docs/design/EMBER_REPLAYS.md, "Playback"): the record's, or, for a
// lab build's rollbacks on a recorded match, what a fighter's GGPO session plays when one side's inputs come late. That
// side's input for frame k is in once frame k + frames is about to play. Until then GGPO guesses it as it does for a
// remote player: that side's last input in, held (nothing in yet: no buttons). When the input comes, a guess it
// contradicts is a misprediction and the session loads the first such frame and plays on again from it; a frame the game
// ignored the inputs of is not one (ggpo_set_inputs_ignored). The record holds no pads for such a frame (SfxtInput.hxx,
// FrameRecord), so the guess after it holds the last pads of a frame the game took, as the player most likely did. The
// decisions (the intro's skip, the WIN's rematch answer) are taken on confirmed inputs only (ConfirmedPrompts.hxx), so a
// frame always plays the record's. On time (0 frames late, a player's replay) every frame plays as recorded, once.
//
// Includes: the standard library and SfxtInput only (tested on its own). Fixed storage; no allocation after construction.

#include "SfxtInput.hxx"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>

namespace sfxt::netplay {

// The side whose inputs come late, and by how many frames (ReplaySeat::late).
struct LateSide {
	int side = 1;   // 0 P1, 1 P2
	int frames = 0; // 0 (on time) .. GGPO_MAX_PREDICTION_FRAMES (SessionSeat's Refusal)
	bool operator==(const LateSide&) const = default;
};

class LateInputs {
public:
	// More frames than a late side may lag behind (GGPO_MAX_PREDICTION_FRAMES, 8): every frame played on a guess stays
	// until its input is in.
	static constexpr int kRing = 16;

	LateInputs(std::span<const FrameRecord> record, LateSide late) : record_(record), late_(late) {}

	// The step that plays frame `next` begins: the late side's inputs up to next - frames are in. The first frame already
	// played on a guess one of them contradicts, which must be loaded and played again from; none when every guess held.
	std::optional<int> Arrived(int next)
	{
		const int in = next - late_.frames;
		std::optional<int> wrong;
		for (int frame = known_ + 1; frame <= (std::min)(in, next - 1); ++frame) {
			const Played& played = played_[Slot(frame)];
			if (played.ignored) continue;
			const Pads truth = Late(Recorded(frame));
			if (!wrong && played.pads != truth) wrong = frame;
			held_ = truth;
		}
		known_ = (std::max)(known_, in);
		return wrong;
	}

	// The record frame `frame` plays with now: the record's while the late side's input for it is in, else the record with
	// that side's pads guessed. `ignored`: the game ignores this frame's inputs, so no guess on it is ever wrong and it
	// plays the record's (no) pads, as a fighter's frame does (BattleInputs).
	FrameRecord Play(int frame, bool ignored)
	{
		FrameRecord played = Recorded(frame);
		if (frame > known_ && !ignored) std::copy(held_.begin(), held_.end(), played.inputs.machine[Machine()].pad);
		played_[Slot(frame)] = {Late(played), ignored};
		return played;
	}

	// The last frame whose inputs are all in; -1 none.
	int Known() const { return known_; }

private:
	using Pads = std::array<std::uint16_t, 2>;
	// How a frame was last played: the late side's pads it got, and whether the game ignored them.
	struct Played {
		Pads pads{};
		bool ignored = false;
	};

	static std::size_t Slot(int frame) { return static_cast<std::size_t>(frame % kRing); }
	std::size_t Machine() const { return static_cast<std::size_t>(late_.side); } // a 1v1: P1 is machine 0, P2 machine 1
	const FrameRecord& Recorded(int frame) const { return record_[static_cast<std::size_t>(frame)]; }
	Pads Late(const FrameRecord& frame) const
	{
		const SfxtInput& input = frame.inputs.machine[Machine()];
		return {input.pad[0], input.pad[1]};
	}

	std::span<const FrameRecord> record_;
	LateSide late_;
	int known_ = -1;
	Pads held_{};                        // GGPO's guess: the late side's last pads in that the game took
	std::array<Played, kRing> played_{}; // by frame % kRing: the frames after known_ (at most late_.frames of them)
};

} // namespace sfxt::netplay
