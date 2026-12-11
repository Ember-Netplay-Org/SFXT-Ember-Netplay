#pragma once

// Why the prompts decide only on gate frames, and why a gate this machine's prompt is up on plays only once every other
// playing machine's input for it has come (docs/design/EMBER_ROLLBACK_CORE.md section 4.6). Two machines in a 1v1, four
// at a table of pairs: "the others" below.
//
// The prompts decide on frames the battle ignores (the intro's, the WIN's), and GGPO never rolls such a frame back
// (ggpo_set_inputs_ignored). Nor does it correct its guess there: GGPO predicts a missing input by repeating the input it
// held when it began predicting, and only a counted misprediction (a rollback) or catching up with that machine ends
// that guess. On an ignored frame a misprediction is not counted, so while a machine runs ahead of another's inputs (a
// link slower than the input delay: most links) that machine's prompt word it reads stays the one it held when the guess
// began, for the whole intro or WIN. The prompt word an unconfirmed ignored frame holds says nothing about the others.
//
// So every prompt decision rests on real words only, by three rules:
//   - the words decide on gate frames alone (every kPromptGateFrames-th frame of the session); every other frame plays
//     the decision its gate made (PromptGates);
//   - a gate decides only when every machine's word carries its bits (all asked for the intro's skip; all are on the
//     rematch prompt): a machine whose own word carries none decides nothing, whatever the others' words say;
//   - a machine plays a gate its own word carries a deciding bit on only once every machine's input for that frame has
//     come (RollbackSession::AdvanceLive waits, counted as a held frame). GGPO's guess then ends when the others' input
//     catches up with the gate, and it hands this frame's real words.
// Where a decision could be made, every machine reads real words; elsewhere none decides.
//
// Why gates: a wait for the others' input costs the link's one-way time less the input delay. Paid on every frame (Beta
// 18 to 21) it played the intro and the WIN at the input delay's frames per one-way time, half speed or less on most
// links and the slowest of three links at a table of pairs (Discord, 2026-12-10: 40 s intros and WINs with "waiting for
// opponent"). Paid once a gate, the frames between run free, and an answer takes effect at most a gate's frames late.
// Game thread.

#include "InputDelay.hxx"
#include "IntroSkipPrompt.hxx"
#include "RematchPrompt.hxx"

#include <array>
#include <cstddef>
#include <cstdint>

namespace sfxt::netplay {

// The prompt bits a decision reads.
constexpr std::uint32_t kDecidingPromptBits = kPromptSkipIntro | rematch::Bits;

// A gate every half second of frames: an answer waits at most this long, and a slow link's wait comes twice a second.
constexpr int kPromptGateFrames = 30;

// Whether the prompts' words decide on `frame`, and the gate whose decision `frame` plays.
constexpr bool PromptGate(int frame) { return frame % kPromptGateFrames == 0; }
constexpr int GateOf(int frame) { return frame - frame % kPromptGateFrames; }

// What a frame's synchronised words decide for the battle: the intro's skip and the WIN's rematch answer. A replay
// carries the decisions themselves (FrameRecord), so a frame the battle ignores need not keep the words GGPO guessed.
constexpr FrameDecisions DecidedBy(const FrameInputs& inputs) { return {IntroSkipDecision(inputs), RematchDecision(inputs)}; }

// Each frame's decisions: a gate's from its words (DecidedBy), every other frame's its gate's. A rollback's replay of a
// gate decides it again from the words it replays; a frame after it reads its own gate's, whichever frames were played
// since. Keyed by the gate, so the answer for a frame is a function of that gate's words alone.
class PromptGates {
public:
	// The decisions frame `frame` plays with, given its synchronised words. Frames come in the session's order (a gate
	// before the frames that follow it, also in a rollback's replay).
	FrameDecisions Decide(int frame, const FrameInputs& synced)
	{
		Entry& entry = ring_[Slot(GateOf(frame))];
		if (PromptGate(frame)) entry = {frame, DecidedBy(synced)};
		return entry.gate == GateOf(frame) ? entry.decisions : FrameDecisions{};
	}

private:
	// A rollback reaches back a few frames (GGPO's prediction window), never past the gate before the last one.
	static constexpr int kGates = 4;

	struct Entry {
		int gate = -1;
		FrameDecisions decisions;
	};

	static std::size_t Slot(int gate) { return static_cast<std::size_t>(gate / kPromptGateFrames % kGates); }

	std::array<Entry, kGates> ring_{};
};

// This machine's prompt words by the frame they are played on, for the frames GGPO's input delay keeps ahead.
class SentPrompts {
public:
	// The word sent for `frame` (the frame it was added on plus the input delay).
	void Sent(int frame, std::uint32_t prompt)
	{
		ring_[Slot(frame)] = {frame, (prompt & kDecidingPromptBits) != 0};
	}

	// Whether `frame` is a gate this machine's word carries a deciding bit on: the frame plays on confirmed inputs only.
	// A frame nothing was sent for (the delay's first frames, which GGPO fills with blank inputs) carries none.
	bool Deciding(int frame) const
	{
		const Entry& entry = ring_[Slot(frame)];
		return PromptGate(frame) && entry.frame == frame && entry.deciding;
	}

private:
	// More frames than the room's input delay may hold (sf4e::InputDelayWireCeiling, 10).
	static constexpr int kFrames = 16;
	static_assert(kFrames > sf4e::InputDelayWireCeiling, "a word is kept until the frame it is played on");

	struct Entry {
		int frame = -1;
		bool deciding = false;
	};

	static std::size_t Slot(int frame) { return static_cast<std::size_t>(frame % kFrames); }

	std::array<Entry, kFrames> ring_{};
};

} // namespace sfxt::netplay
