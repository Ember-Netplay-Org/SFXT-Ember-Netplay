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
#include <optional>

namespace sfxt::netplay {

// The prompt bits a decision reads.
constexpr std::uint32_t kDecidingPromptBits = kPromptSkipIntro | rematch::Bits;

// A gate every half second of frames: an answer waits at most this long, and a slow link's wait comes twice a second.
constexpr int kPromptGateFrames = 30;
// A word is played its input delay after it is sent, so a word sent once a gate's decision is known lands before the
// next gate: after a hold lets go (PromptGates::Over) no later gate reads a bit sent before the machine knew.
static_assert(sf4e::InputDelayWireCeiling < kPromptGateFrames, "the input delay stays under a gate's frames");

// Whether the prompts' words decide on `frame`, and the gate whose decision `frame` plays.
constexpr bool PromptGate(int frame) { return frame % kPromptGateFrames == 0; }
constexpr int GateOf(int frame) { return frame - frame % kPromptGateFrames; }

// What a frame's synchronised words decide for the battle: the intro's skip and the WIN's rematch answer. A replay
// carries the decisions themselves (FrameRecord), so a frame the battle ignores need not keep the words GGPO guessed.
constexpr FrameDecisions DecidedBy(const FrameInputs& inputs) { return {IntroSkipDecision(inputs), RematchDecision(inputs)}; }

// Each frame's decisions: a gate's from its words (DecidedBy), every other frame's its gate's. A rollback's replay of a
// gate decides it again from the words it replays; a frame after it reads its own gate's, whichever frames were played
// since. Keyed by the gate, so the answer for a frame is a function of the gates' words alone.
//
// A rematch hold that lets go is over (a fighter left the prompt: their time ran out, or they went back to the room): a
// gate that decides Run after a gate that decided Hold, and every gate after it, decides Run, whatever its words, and no
// machine sends its bits again (NetplayBattle::LocalPrompt reads Over), so no gate waits on them. Kept in the gates'
// entries, each from the gate before it, so a replay of a gate reads its over as it first did. Over lasts for the rest
// of the battle: a held WIN that let go is never followed by a game in place (only End restarts in place).
class PromptGates {
public:
	// The ring keeps two gates past the oldest frame a load reaches (GameBattle.cxx asserts it against
	// game::kRollbackReach): a replayed gate reads the gate before it.
	static constexpr int kGates = 4;
	static constexpr int kFramesPastReach = (kGates - 2) * kPromptGateFrames;

	// The decisions frame `frame` plays with, given its synchronised words; none when its gate, or the gate a gate is
	// decided after, is not kept: a frame the session cannot decide, which fails it. Frames come in the session's order
	// from frame 0 (a gate before the frames that follow it, also in a rollback's replay).
	std::optional<FrameDecisions> Decide(int frame, const FrameInputs& synced)
	{
		const int gate = GateOf(frame);
		Entry& entry = ring_[Slot(gate)];
		if (PromptGate(frame)) {
			static constexpr Entry kNothingHeld{}; // what the session's first gate is decided after
			const Entry* before = gate == 0 ? &kNothingHeld : Kept(gate - kPromptGateFrames);
			if (!before) return std::nullopt;
			FrameDecisions decided = DecidedBy(synced);
			const bool letGo = before->decisions.rematch == rematch::Win::Hold && decided.rematch == rematch::Win::Run;
			const bool over = before->over || letGo;
			if (over) decided.rematch = rematch::Win::Run;
			entry = {gate, decided, over};
			lastGate_ = gate;
		}
		if (entry.gate != gate) return std::nullopt;
		return entry.decisions;
	}

	// The last gate decided ended a rematch hold that let go: this machine sends no rematch bits any more.
	bool Over() const
	{
		const Entry* last = lastGate_ < 0 ? nullptr : Kept(lastGate_);
		return last && last->over;
	}

private:
	struct Entry {
		int gate = -1;
		FrameDecisions decisions;
		bool over = false;
	};

	static std::size_t Slot(int gate) { return static_cast<std::size_t>(gate / kPromptGateFrames % kGates); }
	const Entry* Kept(int gate) const
	{
		const Entry& entry = ring_[Slot(gate)];
		return entry.gate == gate ? &entry : nullptr;
	}

	std::array<Entry, kGates> ring_{};
	int lastGate_ = -1;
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
