#pragma once

// Which of the battle's input slots each playing machine's pad drives (docs/design/EMBER_2V2.md sections 1 and 3.1).
//
// The battle's input director has one slot per player record of the Request, and player record k plays chara info k:
// in a 1v1 two records, one a side (each human plays a whole team, tagging); with two humans a side four records, in
// the order side 0's point, side 0's partner, side 1's point, side 1's partner (the Setting's constructor gives chara k
// player k; S 0xBE28B0). GGPO numbers the machines in the room's order (netplay::FrameInputs); this map says where each
// one's pad goes. Header only. Includes: the C++ library alone.

#include <array>
#include <cstdint>

#include "game/SidePlayers.hxx"
#include "netplay/SfxtInput.hxx"

namespace sfxt::battle {

struct DirectorSlots {
	// slotOf[p]: the director slot of GGPO player p. Every playing machine has its own slot, below kMaxMachines.
	std::array<std::uint8_t, netplay::kMaxMachines> slotOf{0, 1, 2, 3};

	// GGPO player p is director slot p: the 1v1 room (P1 side 0, P2 side 1) and the lab's battles.
	static constexpr DirectorSlots Identity() { return {}; }
	// A room's match: GGPO player p is the table's seat p (the library's TableSeats: the two leads, then each side's
	// partner), and a lead plays its side's point, a partner its side's partner. One human a side: Identity.
	static constexpr DirectorSlots RoomSeats(game::SidePlayers players) {
		return players == game::SidePlayers::Two ? DirectorSlots{{0, 2, 1, 3}} : Identity();
	}
	// Every one of the first `machines` players has a slot of its own among the first `machines` slots.
	constexpr bool OnePerMachine(int machines) const {
		if (machines < netplay::kMinMachines || machines > netplay::kMaxMachines) return false;
		unsigned taken = 0;
		for (int p = 0; p < machines; ++p) {
			const unsigned slot = slotOf[static_cast<std::size_t>(p)];
			if (slot >= static_cast<unsigned>(machines) || (taken & (1u << slot))) return false;
			taken |= 1u << slot;
		}
		return true;
	}
	bool operator==(const DirectorSlots&) const = default;
};
static_assert(DirectorSlots::Identity().OnePerMachine(2) && DirectorSlots::Identity().OnePerMachine(4));
static_assert(DirectorSlots::RoomSeats(game::SidePlayers::Two).OnePerMachine(4));

// Each machine's pad in the slot the map gives it; slots no machine plays read 0.
constexpr std::array<std::uint16_t, netplay::kMaxMachines> SlotPadsOf(const netplay::FrameInputs& inputs, const DirectorSlots& slots) {
	std::array<std::uint16_t, netplay::kMaxMachines> pads{};
	for (int p = 0; p < inputs.machines && p < netplay::kMaxMachines; ++p)
		pads[slots.slotOf[static_cast<std::size_t>(p)]] = inputs.machine[static_cast<std::size_t>(p)].pad[0];
	return pads;
}

} // namespace sfxt::battle
