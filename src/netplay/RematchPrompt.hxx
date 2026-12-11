#pragma once

// The rematch prompt over the WIN of a game that may go on in place (docs/design/EMBER_MATCH_FLOW.md "Rematch in
// place"): what the fighters' prompt words decide for the WIN, and the decision the battle keeps from frame to frame.
// The bits are the library's (common/RematchInput.hxx: AskingBit, ChoiceBit), carried beside the pads in
// netplay/SfxtInput.hxx's prompt word.
//
// The WIN's frames are ones the battle ignores, where the other machine's word may be a stale guess of GGPO's, so the
// decision follows netplay/ConfirmedPrompts.hxx's rules: it is made only from every playing machine's word (End: every
// fighter chose Rematch; Hold: every one is on the prompt, asked or chosen; Run otherwise), on gate frames only, and a
// gate this machine's word carries the bits on plays on confirmed inputs. The decision is the words' alone: the room's
// offer and its taken result are wall-clock events that come on different frames on each machine, and they reach the
// decision only through the bits each machine's own runtime sends (none without a held result). Game thread.

#include "RematchInput.hxx"
#include "SfxtInput.hxx"

namespace sfxt::netplay {

namespace rematch = sf4e::rematch;

// What a frame's words, one per playing machine, decide for the WIN.
constexpr rematch::Win RematchDecision(const FrameInputs& inputs)
{
	bool chosen = true, onPrompt = true;
	for (const SfxtInput& machine : Playing(inputs)) {
		chosen = chosen && (machine.prompt & rematch::ChoiceBit);
		onPrompt = onPrompt && (machine.prompt & rematch::Bits);
	}
	if (chosen) return rematch::Win::End;
	return onPrompt ? rematch::Win::Hold : rematch::Win::Run;
}

class RematchPrompt {
public:
	// One frame: its decision (made from its words, or carried by a replay) and the fighters who chose Rematch in its
	// words. Run once the game refused a Restart (Refuse), and for the rest of a WIN whose hold let go (Over).
	rematch::Win Frame(rematch::Win decided, unsigned choices)
	{
		if (decision_ == rematch::Win::Hold && decided == rematch::Win::Run) over_ = true;
		decision_ = refused_ || over_ ? rematch::Win::Run : decided;
		choices_ = choices;
		return decision_;
	}

	// The prompt held this WIN and let go (a fighter left it: their time ran out, or they went back to the room): the WIN
	// runs out as the game has it and no word decides anything more over it, so no machine sends its bits again
	// (NetplayBattle::LocalPrompt) and none waits for another's at a gate. The same frame on every machine: it is the
	// frames' decision. Until the next game in place (NextGame).
	bool Over() const { return over_; }
	// The battle's Restart started the next game: its WIN asks again.
	void NextGame() { over_ = false; }

	// The fighters who chose Rematch in a frame's synchronised prompt words: bit m machine m. What the
	// WIN shows; nothing decides on it.
	static unsigned ChoicesIn(const FramePrompts& prompts)
	{
		unsigned choices = 0;
		for (std::size_t machine = 0; machine < prompts.machine.size(); ++machine)
			if (prompts.machine[machine] & rematch::ChoiceBit) choices |= 1u << machine;
		return choices;
	}

	// Every fighter chose (End), every one is still on the prompt (Hold), or the WIN runs as the game has it (Run).
	rematch::Win Decision() const { return decision_; }
	// The fighters who chose Rematch on the last frame: bit m machine m.
	unsigned Choices() const { return choices_; }
	// The prompt holds the WIN: its last wait does not run out and the battle does not leave.
	bool Holding() const { return decision_ != rematch::Win::Run; }

	// The game refused the Restart (its message table is absent): a hold could never end, so the prompt decides Run for
	// the rest of the battle, on every machine alike (the same exe refuses on the same frame).
	void Refuse() { refused_ = true; }

private:
	rematch::Win decision_ = rematch::Win::Run;
	unsigned choices_ = 0;
	bool refused_ = false;
	bool over_ = false;
};

} // namespace sfxt::netplay
