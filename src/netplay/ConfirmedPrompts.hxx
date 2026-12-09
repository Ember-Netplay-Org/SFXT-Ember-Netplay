#pragma once

// Why a frame on which this machine's prompt is up plays only once every other playing machine's input for it has come
// (docs/design/EMBER_ROLLBACK_CORE.md section 4.6). Two machines in a 1v1, four at a table of pairs: "the others" below.
//
// The prompts decide on frames the battle ignores (the intro's, the WIN's), and GGPO never rolls such a frame back
// (ggpo_set_inputs_ignored). Nor does it correct its guess there: GGPO predicts a missing input by repeating the input it
// held when it began predicting, and only a counted misprediction (a rollback) or catching up with that machine ends
// that guess. On an ignored frame a misprediction is not counted, so while a machine runs ahead of another's inputs (a
// link slower than the input delay: most links) that machine's prompt word it reads stays the one it held when the guess
// began, for the whole intro or WIN. The prompt word an unconfirmed ignored frame holds says nothing about the others.
//
// So every prompt decision rests on real words only, by two rules:
//   - a decision is made only when every machine's word carries its bits (all asked for the intro's skip; all are on the
//     rematch prompt): a machine whose own word carries none decides nothing, whatever the others' words say;
//   - a machine plays a frame its own word carries a deciding bit on only once every machine's input for that frame has
//     come (RollbackSession::AdvanceLive waits, counted as a held frame). GGPO's guess then ends when the others'
//     input catches up with the last frame asked for, and it hands this frame's real words.
// Where a decision could be made, every machine reads real words; elsewhere none decides. Game thread.

#include "InputDelay.hxx"
#include "IntroSkipPrompt.hxx"
#include "RematchPrompt.hxx"

#include <array>
#include <cstdint>

namespace sfxt::netplay {

// The prompt bits a decision reads.
constexpr std::uint32_t kDecidingPromptBits = kPromptSkipIntro | rematch::Bits;

// What a frame's synchronised words decide for the battle: the intro's skip and the WIN's rematch answer. A replay
// carries the decisions themselves (FrameRecord), so a frame the battle ignores need not keep the words GGPO guessed.
constexpr FrameDecisions DecidedBy(const FrameInputs& inputs) { return {IntroSkipDecision(inputs), RematchDecision(inputs)}; }

// This machine's prompt words by the frame they are played on, for the frames GGPO's input delay keeps ahead.
class SentPrompts {
public:
	// The word sent for `frame` (the frame it was added on plus the input delay).
	void Sent(int frame, std::uint32_t prompt)
	{
		ring_[Slot(frame)] = {frame, (prompt & kDecidingPromptBits) != 0};
	}

	// Whether this machine's word for `frame` carries a deciding bit: the frame plays on confirmed inputs only. A frame
	// nothing was sent for (the delay's first frames, which GGPO fills with blank inputs) carries none.
	bool Deciding(int frame) const
	{
		const Entry& entry = ring_[Slot(frame)];
		return entry.frame == frame && entry.deciding;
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
