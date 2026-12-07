#pragma once

// The rematch prompt over the WIN of a game that may go on in place (docs/design/EMBER_MATCH_FLOW.md "Rematch in
// place"): what the fighters' prompt words decide for the WIN, and the decision the battle keeps from frame to frame.
// The bits are the library's (common/RematchInput.hxx: AskingBit, ChoiceBit), carried beside the pads in
// netplay/SfxtInput.hxx's prompt word.
//
// The WIN's frames are ones the battle ignores, where the other machine's word may be a stale guess of GGPO's, so the
// decision follows netplay/ConfirmedPrompts.hxx's rules: it is made only from both machines' words (End: both chose
// Rematch; Hold: both are on the prompt, asked or chosen; Run otherwise), and a frame this machine's word carries the
// bits on plays on confirmed inputs. The decision is the words' alone: the room's offer and its taken result are wall-clock
// events that come on different frames on the two machines, and they reach the decision only through the bits each
// machine's own runtime sends (none without a held result). Game thread.

#include "RematchInput.hxx"
#include "SfxtInput.hxx"

namespace sfxt::netplay {

namespace rematch = sf4e::rematch;

// What a frame's two words decide for the WIN.
constexpr rematch::Win RematchDecision(const FrameInputs& inputs)
{
	const std::uint32_t p1 = inputs.machine[0].prompt, p2 = inputs.machine[1].prompt;
	if ((p1 & rematch::ChoiceBit) && (p2 & rematch::ChoiceBit)) return rematch::Win::End;
	return (p1 & rematch::Bits) && (p2 & rematch::Bits) ? rematch::Win::Hold : rematch::Win::Run;
}

class RematchPrompt {
public:
	// One frame: its decision (made from its words, or carried by a replay) and the fighters who chose Rematch in its
	// words. Run once the game refused a Restart (Refuse).
	rematch::Win Frame(rematch::Win decided, unsigned choices)
	{
		decision_ = refused_ ? rematch::Win::Run : decided;
		choices_ = choices;
		return decision_;
	}

	// The fighters who chose Rematch in a frame's synchronised prompt words: bit 0 machine 0, bit 1 machine 1. What the
	// WIN shows; nothing decides on it.
	static unsigned ChoicesIn(const FramePrompts& prompts)
	{
		unsigned choices = 0;
		if (prompts.machine[0] & rematch::ChoiceBit) choices |= 1u;
		if (prompts.machine[1] & rematch::ChoiceBit) choices |= 2u;
		return choices;
	}

	// Both chose (End), both are still on the prompt (Hold), or the WIN runs as the game has it (Run).
	rematch::Win Decision() const { return decision_; }
	// The fighters who chose Rematch on the last frame: bit 0 machine 0, bit 1 machine 1.
	unsigned Choices() const { return choices_; }
	// The prompt holds the WIN: its last wait does not run out and the battle does not leave.
	bool Holding() const { return decision_ != rematch::Win::Run; }

	// Whether this WIN's Restart has been posted: the edge, so it is sent once, not on every frame the two words still
	// carry the choice. Cleared on the first frame the battle is no longer finished (the next game runs) and by a Load
	// that restores a frame at or before the one that posted it (GameBattle).
	bool Restarted() const { return restarted_; }
	void NoteRestart() { restarted_ = true; }
	void ClearRestart() { restarted_ = false; }
	// The game refused the Restart (its message table is absent): a hold could never end, so the prompt decides Run for
	// the rest of the battle, on both machines alike (the same exe refuses on the same frame).
	void Refuse() { refused_ = true; }

private:
	rematch::Win decision_ = rematch::Win::Run;
	unsigned choices_ = 0;
	bool restarted_ = false;
	bool refused_ = false;
};

} // namespace sfxt::netplay
