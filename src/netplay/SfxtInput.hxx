#pragma once

// The input GGPO carries for one playing machine per frame, and what one frame
// gives the battle (docs/design/EMBER_ROLLBACK_CORE.md section 4.6).
//
// GGPO players are machines, not fighters: GGPO matches endpoints by address.
// This slice is 1v1 on two machines, so machine p's pad[0] is the battle's
// director slot p and pad[1] stays 0 (2v2 on two machines will use it). The
// battle's pad word is 32-bit but its values fit in 16 (the native wire cut it
// to 16 too, R29), so the game masks its local read before it is sent.
//
// `prompt` carries the machine's prompt bits beside the pads: the library's
// rematch bits, and this app's intro-skip request (netplay/IntroSkipPrompt.hxx).
// They travel with the frame so both machines see them on the same frame, and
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

// Playing machines in one GGPO session. This slice: 1v1.
constexpr int kMaxMachines = 2;

// Every machine's input for one frame, indexed by GGPO player (0 = P1), laid
// out as ggpo_synchronize_input writes it.
struct FrameInputs {
	std::array<SfxtInput, kMaxMachines> machine{};
	bool operator==(const FrameInputs&) const = default;
};
static_assert(sizeof(FrameInputs) == kMaxMachines * kGgpoInputBytes, "synchronize_input writes one input per machine");

// Everyone's prompt word on one frame, as GGPO synchronized them, kept beside the frame's pads for the choices the
// room's WIN shows (netplay/RematchPrompt.hxx). They are not part of what the game gets.
struct FramePrompts {
	std::array<std::uint32_t, kMaxMachines> machine{};
	bool operator==(const FramePrompts&) const = default;
};

// The decisions a frame plays with, made from its synchronised prompt words: whether both players asked for the intro's
// skip (netplay/IntroSkipPrompt.hxx) and what the WIN's rematch prompt answered (netplay/RematchPrompt.hxx). They are the
// whole of what the words decide; a word itself may be GGPO's guess on a frame the battle ignores.
struct FrameDecisions {
	bool introSkip = false;
	sf4e::rematch::Win rematch = sf4e::rematch::Win::Run;
	bool operator==(const FrameDecisions&) const = default;
};

// What a frame gives the battle: the pads the game sees, the frame's synchronised prompt words (the room's WIN shows
// them), and its decisions. The prompt bits never reach the pads; on a frame whose inputs the battle ignores
// (BattleGame::InputsIgnored) neither do the pads, so whatever the machines happened to send there, or GGPO guessed,
// cannot change the simulation. Every pass (live, rollback, synctest) builds its frame here, so a frame plays alike on
// each.
struct BattleFrame {
	FrameInputs inputs;
	FramePrompts prompts;
	FrameDecisions decisions;
};

constexpr BattleFrame BattleInputs(FrameInputs synced, bool inputsIgnored, FrameDecisions decisions)
{
	BattleFrame frame;
	frame.prompts = {};
	for (int machine = 0; machine < kMaxMachines; ++machine) frame.prompts.machine[machine] = synced.machine[machine].prompt;
	for (SfxtInput& input : synced.machine) {
		input.prompt = 0;
		if (inputsIgnored) input.pad[0] = input.pad[1] = 0;
	}
	frame.inputs = synced;
	frame.decisions = decisions;
	return frame;
}

// One frame as it was played, the way a replay needs it and the way both machines agree on it: the pads the game got and
// the frame's decisions. The prompt words are not kept. A frame whose inputs the battle ignores is never rolled back
// (ggpo_set_inputs_ignored), so the word one machine holds there can be GGPO's guess of the other's input, while the
// decisions the frame played are the same on every machine.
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

// One frame as it was played, the way a replay needs it and the way both machines agree on it: the pads the game got and
// the frame's decisions. The prompt words are not kept. A frame whose inputs the battle ignores is never rolled back
// (ggpo_set_inputs_ignored), so the word one machine holds there can be GGPO's guess of the other's input, while the
// decisions the frame played are the same on every machine.
struct FrameRecord {
	FrameInputs inputs;
	FrameDecisions decisions;
	bool operator==(const FrameRecord&) const = default;
};

constexpr FrameRecord RecordOf(const BattleFrame& frame) { return {frame.inputs, frame.decisions}; }

// The frame a replay plays: the record as the game took it.
constexpr BattleFrame ReplayFrame(const FrameRecord& record) { return {record.inputs, record.decisions}; }

} // namespace sfxt::netplay
