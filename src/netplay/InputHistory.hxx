#pragma once

// The inputs each frame of a session was played on, kept once they are final, for whatever records the match (a
// replay: battle/ReplayRecorder; docs/design/EMBER_REPLAYS.md section 3).
//
// The session notes every frame it plays, live or replayed after a rollback, with the inputs the frame was
// synchronized with: the pads as the machines sent them (a frame whose inputs the game ignores included, though the
// game is handed zeros for it) and the prompt bits, which the game never sees. A replay needs both to reach the same
// intro-skip decision the frame was played on (IntroSkipPrompt.hxx). A rollback's new play of a frame replaces the old
// one. A frame is final once it has been played and every machine's input for it is in. The session says so between
// GGPO calls (Confirm), as it publishes checkpoints (CheckpointLog): inside a call a rollback may still be about to play
// a confirmed frame again. A final frame never changes.
//
// Fixed storage, no allocation per frame: a ring of the newest kFrames frames played. A reader keeps its own place and
// reads the final frames it has not read yet (At). A frame the ring has dropped reads null: the reader fell more than
// kFrames behind the session, and takes it as frames lost.

#include "SfxtInput.hxx"

#include <array>
#include <cstdint>

namespace sfxt::netplay {

class InputHistory {
public:
	// Eight and a half seconds of frames: the session runs at most GGPO's prediction window past its confirmed frame,
	// and a reader reads at every outer frame.
	static constexpr int kFrames = 512;

	// Frame `frame` was played on `inputs`. Frames come in GGPO's order: the next frame, or one played before (a
	// rollback's). A frame that is final already, one past the next, or one the ring no longer holds (a rollback deeper
	// than the ring) is refused and counted: never expected.
	void Played(int frame, const FrameInputs& inputs);
	// The frames before `frames` that have been played are final. Never goes back.
	void Confirm(int frames);

	// Frames 0 .. Final() - 1 are final.
	int Final() const { return final_; }
	// A final frame's synced inputs (pads and prompt bits) while the ring holds it; null for any other frame.
	const FrameInputs* At(int frame) const;
	// Plays refused (see Played).
	std::uint64_t Refused() const { return refused_; }

private:
	std::array<FrameInputs, kFrames> ring_{};
	int played_ = 0; // frames played: the next new frame is this one
	int final_ = 0;
	std::uint64_t refused_ = 0;
};

} // namespace sfxt::netplay
