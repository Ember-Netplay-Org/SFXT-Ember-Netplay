#pragma once

// The frames of a session as they were played, kept once they are final, for whatever records the match (a replay:
// battle/ReplayRecorder; docs/design/EMBER_REPLAYS.md section 3).
//
// The session notes every frame it plays, live or replayed after a rollback, as the game got it and both machines agree
// on it (SfxtInput.hxx's FrameRecord): the pads (zeros on a frame whose inputs the game ignores) and the frame's
// decisions, the intro's skip and the WIN's rematch prompt (netplay/IntroSkipPrompt.hxx, RematchPrompt.hxx). The prompt
// words are not kept: a frame the battle ignores is never rolled back (ggpo_set_inputs_ignored), so the word one machine
// holds there may be GGPO's guess of the other's input, while the decisions the frame played are the same on every
// machine. A rollback's new play of a frame replaces the old one. A frame is final once it has been played and every
// machine's input for it is in. The session says so between GGPO calls (Confirm), as it publishes checkpoints
// (CheckpointLog): inside a call a rollback may still be about to play a confirmed frame again. A final frame never
// changes.
//
// Fixed storage, no allocation per frame: a ring of the newest kFrames frames played. A reader keeps its own place and
// reads the final frames it has not read yet (At). A frame the ring has dropped reads null: the reader fell more than
// kFrames behind the session, and takes it as frames lost.

#include "SfxtInput.hxx"

#include <array>
#include <cstdint>
#include <span>

namespace sfxt::netplay {

class InputHistory {
public:
	// Eight and a half seconds of frames: the session runs at most GGPO's prediction window past its confirmed frame,
	// and a reader reads at every outer frame.
	static constexpr int kFrames = 512;

	// Frame `frame` was played as `record`. Frames come in GGPO's order: the next frame, or one played before (a
	// rollback's). A frame that is final already, one past the next, or one the ring no longer holds (a rollback deeper
	// than the ring) is refused and counted: never expected.
	void Played(int frame, const FrameRecord& record);
	// The frames before `frames` that have been played are final. Never goes back.
	void Confirm(int frames);
	// A viewer restored a prior state. Discard practice inputs and rebuild just the visible ring.
	void RestoreReplay(std::span<const FrameRecord> before);

	// Frames 0 .. Final() - 1 are final.
	int Final() const { return final_; }
	// A final frame as it was played while the ring holds it; null for any other frame.
	const FrameRecord* At(int frame) const;
	// Plays refused (see Played).
	std::uint64_t Refused() const { return refused_; }

private:
	std::array<FrameRecord, kFrames> ring_{};
	int played_ = 0; // frames played: the next new frame is this one
	int final_ = 0;
	std::uint64_t refused_ = 0;
};

} // namespace sfxt::netplay
