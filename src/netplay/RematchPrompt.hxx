#pragma once

// The rematch prompt over the WIN of a game that may go on in place (docs/design/EMBER_MATCH_FLOW.md "Rematch in
// place"): what each fighter's input says on the frame just played, and what the frame decides. The bits are the
// library's (common/RematchInput.hxx), carried beside the pads in netplay/SfxtInput.hxx's prompt word; this class only
// reads them, so the decision is the same on both machines on the same frame, live or in a rollback's replay.
//
// Until a game's result is taken the prompt is not due and every frame is Run. A taken result the room offers the next
// game for opens it: Hold while either fighter is still asked, End once both chose, Run once neither is asking any more
// (the prompt's time ran out, or a fighter declined). A game that goes on in place leaves the prompt open on its last
// choice until the next game's result; the battle's own end query keeps its bits out of the new game (a frame the
// battle has not finished reads no decision here). Game thread.

#include "RematchInput.hxx"

#include <cstdint>

namespace sfxt::netplay {

namespace rematch = sf4e::rematch;

class RematchPrompt {
public:
	// A game's result is taken: whether the room offers to go on in place. False: the prompt is closed and the game
	// leaves as it always did. A held result is still open until this is called again.
	void Result(bool offered)
	{
		offered_ = offered;
		decision_ = offered ? rematch::Win::Hold : rematch::Win::Run;
		choices_ = 0;
		restarted_ = false;
	}

	// One frame's synchronised prompt words (machine 0's, machine 1's), as GGPO gave them. The frame's decision, which
	// the battle acts on; Run while no result is held.
	rematch::Win Frame(std::uint32_t machine0, std::uint32_t machine1)
	{
		if (!offered_) {
			decision_ = rematch::Win::Run;
			choices_ = 0;
			return decision_;
		}
		decision_ = rematch::Decide(machine0, machine1);
		choices_ = 0;
		if (machine0 & rematch::ChoiceBit) choices_ |= 1u;
		if (machine1 & rematch::ChoiceBit) choices_ |= 2u;
		return decision_;
	}

	// A result is held for the prompt.
	bool Due() const { return offered_; }
	// Both chose (End), a fighter is still asked (Hold), or the prompt is over (Run).
	rematch::Win Decision() const { return decision_; }
	// The fighters who chose Rematch on the last frame: bit 0 machine 0, bit 1 machine 1.
	unsigned Choices() const { return choices_; }
	// The result is held and the prompt has not ended: the WIN stays up and the combatants' answer decides it.
	bool Holding() const { return offered_ && decision_ != rematch::Win::Run; }

	// Whether this game's Restart has been posted: the edge, so it is sent once per game, not on every frame the two
	// prompt words still carry the choice. Cleared by a new result (the next game) and by the battle's Load when a
	// rollback restores a frame before the one that posted it (GameBattle::Load).
	bool Restarted() const { return restarted_; }
	void NoteRestart() { restarted_ = true; }
	void ClearRestart() { restarted_ = false; }

private:
	bool offered_ = false;
	rematch::Win decision_ = rematch::Win::Run;
	unsigned choices_ = 0;
	bool restarted_ = false;
};

} // namespace sfxt::netplay
