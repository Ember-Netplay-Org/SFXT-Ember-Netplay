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
// `prompt` carries the library's rematch prompt bits beside the pads. They
// travel with the frame so both machines see them on the same frame, and they
// never reach the game: GameInputs clears them.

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

// Every machine's prompt word on one frame, before GameInputs clears them from what the game gets: the frame's rematch
// decision (netplay/RematchPrompt.hxx). The prompts are part of the synchronised inputs, so every pass over a frame sees
// the same ones, live or replayed.
struct FramePrompts {
	std::array<std::uint32_t, kMaxMachines> machine{};
	bool operator==(const FramePrompts&) const = default;
};

constexpr FramePrompts PromptsOf(const FrameInputs& inputs)
{
	FramePrompts prompts;
	for (int machine = 0; machine < kMaxMachines; ++machine) prompts.machine[machine] = inputs.machine[machine].prompt;
	return prompts;
}

// What a frame on `synced` gives the battle. The prompt bits never do; on a
// frame whose inputs the battle ignores (BattleGame::InputsIgnored) the pads
// do not either, so whatever the machines happened to send there, or GGPO
// guessed, cannot change the simulation. Every pass (live, rollback, synctest)
// goes through this, so a frame plays alike on each.
constexpr FrameInputs GameInputs(FrameInputs synced, bool inputsIgnored)
{
	for (SfxtInput& input : synced.machine) {
		input.prompt = 0;
		if (inputsIgnored) input.pad[0] = input.pad[1] = 0;
	}
	return synced;
}

} // namespace sfxt::netplay
