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
// `prompt` carries the library's rematch prompt bits beside the pads. They
// travel with the frame so every machine sees them on the same frame, and they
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
