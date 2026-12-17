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
	static_assert(netplay::kMaxMachines == game::kMaxSlots, "every playing machine has a slot entry");

	// slotOf[p]: the native director slot of GGPO player p (game::kNoSlot for unused seats past the lineup's seats).
	std::array<std::uint8_t, netplay::kMaxMachines> slotOf{0, 1, 2, 3};

	// GGPO player p is director slot p: the 1v1 room (P1 side 0, P2 side 1), CoopTraining's left pair (machines 0, 1;
	// native slot 2 neutral) and the lab's battles.
	static constexpr DirectorSlots Identity() { return {}; }
	// A room's match, from the lineup's typed spec: Singles [0, 1], CoopTraining [0, 1] (native slot 2 neutral empty
	// dummy), DuoVsSolo [0, 2, 1], Scramble/Tag [0, 2, 1, 3]; unused entries stay kNoSlot. An invalid lineup maps none.
	static constexpr DirectorSlots RoomSeats(game::Lineup lineup) {
		const game::LineupSpec* spec = game::SpecOf(lineup);
		if (!spec) return DirectorSlots{{game::kNoSlot, game::kNoSlot, game::kNoSlot, game::kNoSlot}};
		return DirectorSlots{spec->directorSlot};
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
	// Whether these map `lineup`'s playing machines to its human-owned native director slots: a valid lineup,
	// `machines == spec->seats`, and distinct slots each owned by a human seat of `lineup` (CoopTraining's neutral
	// dummy slot 2 can never be owned by a machine).
	constexpr bool Seats(game::Lineup lineup, int machines) const {
		const game::LineupSpec* spec = game::SpecOf(lineup);
		if (!spec || machines != spec->seats || machines < netplay::kMinMachines || machines > netplay::kMaxMachines)
			return false;
		unsigned taken = 0;
		for (int p = 0; p < machines; ++p) {
			const std::uint8_t slot = slotOf[static_cast<std::size_t>(p)];
			if (!spec->OwnsDirectorSlot(slot) || (taken & (1u << slot))) return false;
			taken |= 1u << slot;
		}
		return true;
	}
	bool operator==(const DirectorSlots&) const = default;
};
static_assert(DirectorSlots::Identity().OnePerMachine(2) && DirectorSlots::Identity().OnePerMachine(4));
static_assert(DirectorSlots::RoomSeats(game::Lineup::Scramble).OnePerMachine(4));
static_assert(DirectorSlots::Identity().Seats(game::Lineup::Singles, 2) && DirectorSlots::Identity().Seats(game::Lineup::CoopTraining, 2));
static_assert(DirectorSlots::RoomSeats(game::Lineup::CoopTraining).Seats(game::Lineup::CoopTraining, 2));
static_assert(DirectorSlots::RoomSeats(game::Lineup::DuoVsSolo).Seats(game::Lineup::DuoVsSolo, 3));
static_assert(DirectorSlots::RoomSeats(game::Lineup::Tag).Seats(game::Lineup::Tag, 4));
static_assert(!DirectorSlots::RoomSeats(game::Lineup::Tag).Seats(game::Lineup::CoopTraining, 2));
static_assert(!DirectorSlots{{0, 2, game::kNoSlot, game::kNoSlot}}.Seats(game::Lineup::CoopTraining, 2));
static_assert(!DirectorSlots::RoomSeats(static_cast<game::Lineup>(99)).Seats(static_cast<game::Lineup>(99), 2));

// Each machine's pad in the slot the map gives it; slots no machine plays (including CoopTraining's neutral slot 2) read 0.
constexpr std::array<std::uint16_t, netplay::kMaxMachines> SlotPadsOf(const netplay::FrameInputs& inputs, const DirectorSlots& slots) {
	std::array<std::uint16_t, netplay::kMaxMachines> pads{};
	const int machines = inputs.machines < 0 ? 0 : (inputs.machines > netplay::kMaxMachines ? netplay::kMaxMachines : inputs.machines);
	for (int p = 0; p < machines; ++p) {
		const std::size_t slot = slots.slotOf[static_cast<std::size_t>(p)];
		if (slot < pads.size()) pads[slot] = inputs.machine[static_cast<std::size_t>(p)].pad[0];
	}
	return pads;
}

} // namespace sfxt::battle
