// One GGPO input per playing machine (BUILD_PLAN D3): 4 bytes = 2 x u16 pads, the machine's lowest owned fighter slot
// in the low half and its second slot in the high half. GGPO matches endpoints by address, so a machine's local pair
// cannot be two remote players; and a GGPO spectator stream carries at most 18 B, so 4 machines x 4 B = 16 fits where
// 8-B inputs would not. The game's pad words fit in 16 bits (the native wire already truncates them).
// Packing drops the bits above 16, so the simulation must feed every slot, local ones included, from
// UnpackSlotPads(ggpo_synchronize_input output), never from the raw pad, or a local bit above 16 desyncs.
// Header-only and free of Windows and game includes: the sidecar, the GGPO mesh test (GG1) and the unit tests share it.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace sfxt::net {

// The director's fighter slots (D+0x4C is a 4-bit mask: 2v2 is the largest battle).
constexpr int kMaxSlots = 4;
// A machine with more local fighters than fit in one GGPO input refuses netplay (D3).
constexpr int kMaxSlotsPerMachine = 2;
constexpr uint32_t kAllSlotsMask = (1u << kMaxSlots) - 1;
constexpr uint32_t kPadBits = 0xFFFF;

using SlotPads = std::array<uint32_t, kMaxSlots>;

constexpr int SlotCount(uint32_t mask) {
	int n = 0;
	for (; mask; mask &= mask - 1) ++n;
	return n;
}

constexpr int LowestSlot(uint32_t mask) {
	for (int slot = 0; slot < kMaxSlots; ++slot)
		if (mask & (1u << slot)) return slot;
	return -1;
}

// Whether a machine with this slot mask can play over GGPO: at least one slot, at most two, all of them real slots.
constexpr bool PackableMask(uint32_t mask) {
	return mask != 0 && (mask & ~kAllSlotsMask) == 0 && SlotCount(mask) <= kMaxSlotsPerMachine;
}

// This machine's GGPO input from the pads of the slots it owns. Pads of slots outside the mask are not sent, and a
// mask that is not PackableMask packs only its first two slots (the plan never lets one through: SlotMap refuses it).
inline uint32_t PackMachineInput(uint32_t ownedMask, const SlotPads& pads) {
	uint32_t input = 0;
	int half = 0;
	for (int slot = 0; slot < kMaxSlots && half < kMaxSlotsPerMachine; ++slot) {
		if (!(ownedMask & (1u << slot))) continue;
		input |= (pads[slot] & kPadBits) << (16 * half);
		++half;
	}
	return input;
}

// The inverse for one machine: writes its owned slots' pads from its input and leaves the others alone.
inline void UnpackMachineInput(uint32_t ownedMask, uint32_t input, SlotPads& pads) {
	int half = 0;
	for (int slot = 0; slot < kMaxSlots && half < kMaxSlotsPerMachine; ++slot) {
		if (!(ownedMask & (1u << slot))) continue;
		pads[slot] = (input >> (16 * half)) & kPadBits;
		++half;
	}
}

// Every slot's pad after ggpo_synchronize_input: machineMasks[i] is the slot mask of GGPO player i + 1 (the plan's
// player_num order) and inputs[i] its input. Slots no machine owns read 0 (no buttons).
inline SlotPads UnpackSlotPads(const uint32_t* machineMasks, const uint32_t* inputs, size_t machines) {
	SlotPads pads{};
	for (size_t i = 0; i < machines; ++i) UnpackMachineInput(machineMasks[i], inputs[i], pads);
	return pads;
}

} // namespace sfxt::net
