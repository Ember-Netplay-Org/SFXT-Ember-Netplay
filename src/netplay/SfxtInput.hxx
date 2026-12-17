#pragma once

// The input GGPO carries for one playing machine per frame, and what one frame
// gives the battle (docs/design/EMBER_ROLLBACK_CORE.md section 4.6,
// docs/design/EMBER_2V2.md section 3.1).
//
// GGPO players are machines, not fighters: GGPO matches endpoints by address.
// A machine plays one fighter: its pad[0] is that fighter's pad, and pad[1]
// stays 0 (a second local fighter on one machine is not played). A 1v1 has two
// machines, a 2v2 of four humans four. Which of the battle's input slots a
// machine's pad drives is the game's map (battle/DirectorSlots), not this
// layer's. The battle's pad word is 32-bit but its values fit in 16 (the native
// wire cut it to 16 too, R29), so the game masks its local read before it is
// sent.
//
// `prompt` carries the machine's prompt bits beside the pads: the library's
// rematch bits, and this app's intro-skip request (netplay/IntroSkipPrompt.hxx).
// They travel with the frame so every machine sees them on the same frame, and
// they never reach the game: BattleInputs clears them. What they decide (the
// intro's skip, the WIN's rematch prompt) does reach the simulation, as the
// frame's decisions (FrameDecisions below).

#include "RematchInput.hxx"

#include <array>
#include <cstddef>
#include <cstdint>

namespace sfxt::netplay {

struct SfxtInput {
	std::uint16_t pad[2] = {};
	std::uint32_t prompt = 0;
	bool operator==(const SfxtInput&) const = default;
};

// The room's fixed GGPO input size: sf4e::session::GgpoInputBytes
// (session/MatchAuthority.hxx). This layer may not include the library's
// session/ headers (section 4.1), so ember/RoomBattle.cxx asserts the two equal.
constexpr std::size_t kGgpoInputBytes = 8;
static_assert(sizeof(SfxtInput) == kGgpoInputBytes, "one machine's input is the room's GGPO input size");

// Playing machines in one GGPO session: two in a 1v1, four in a 2v2 (GGPO_MAX_PLAYERS).
constexpr int kMinMachines = 2;
constexpr int kMaxMachines = 4;

// Every playing machine's input for one frame, indexed by GGPO player (0 = P1),
// laid out as ggpo_synchronize_input writes it, and how many machines play it.
// The entries from `machines` on stay zero.
struct FrameInputs {
	std::array<SfxtInput, kMaxMachines> machine{};
	int machines = kMinMachines;
	bool operator==(const FrameInputs&) const = default;
};

// The playing machines' inputs of a frame, for a range-for.
struct PlayingMachines {
	const SfxtInput* first;
	const SfxtInput* last;
	const SfxtInput* begin() const { return first; }
	const SfxtInput* end() const { return last; }
};
constexpr PlayingMachines Playing(const FrameInputs& inputs)
{
	return {inputs.machine.data(), inputs.machine.data() + inputs.machines};
}

// The simulation decisions a frame plays with and a replay records: skip the current cutscene (intro or floor) and
// the WIN's synchronised rematch answer. Pure simulation state; no live UI fields.
struct FrameDecisions {
	bool introSkip = false;
	sf4e::rematch::Win rematch = sf4e::rematch::Win::Run;
	bool operator==(const FrameDecisions&) const = default;
};

// A gate's confirmed answer for one live frame: the simulation decisions beside the confirmed rematch-choice bitmask
// shown only on the live WIN UI (never serialized into FrameRecord).
struct ConfirmedPrompt {
	FrameDecisions decisions;
	unsigned rematchChoices = 0;
	bool operator==(const ConfirmedPrompt&) const = default;
};

// What a frame gives the battle: the pads, simulation decisions and live-only UI/practice context. Prompt bits never
// reach the pads; on a frame the battle ignores (BattleGame::InputsIgnored) neither do the pads, so whatever the
// machines happened to send there, or GGPO guessed, cannot change the simulation. Every pass (live, rollback, synctest)
// builds its frame here, so a frame plays alike on each.
struct BattleFrame {
	FrameInputs inputs;
	FrameDecisions decisions;
	unsigned rematchChoices = 0; // live WIN UI only (confirmed on gate); never serialized into a recording
	bool practice = false;       // local takeover only; never serialized into a recording
};

constexpr BattleFrame BattleInputs(FrameInputs synced, bool inputsIgnored, ConfirmedPrompt prompt)
{
	BattleFrame frame;
	for (SfxtInput& input : synced.machine) {
		input.prompt = 0;
		if (inputsIgnored) input.pad[0] = input.pad[1] = 0;
	}
	frame.inputs = synced;
	frame.decisions = prompt.decisions;
	frame.rematchChoices = prompt.rematchChoices;
	return frame;
}

// One frame as it was played, the way a replay needs it and the way every machine agrees on it: the pads the game got and
// the frame's simulation decisions. The prompt words and live UI choices are not kept. A frame whose inputs the battle
// ignores is never rolled back (ggpo_set_inputs_ignored), so the word one machine holds there can be GGPO's guess of
// the other's input, while the decisions the frame played are the same on every machine.
struct FrameRecord {
	FrameInputs inputs;
	FrameDecisions decisions;
	bool operator==(const FrameRecord&) const = default;
};

constexpr FrameRecord RecordOf(const BattleFrame& frame) { return {frame.inputs, frame.decisions}; }

// The frame a replay plays: the record as the game took it. A record has no prompt words (SfxtInput.hxx), and the game
// reads only its decisions.
constexpr BattleFrame ReplayFrame(const FrameRecord& record)
{
	BattleFrame frame;
	frame.inputs = record.inputs;
	frame.decisions = record.decisions;
	return frame;
}

} // namespace sfxt::netplay
