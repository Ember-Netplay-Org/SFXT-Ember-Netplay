#pragma once

// The Vfx containers' free-slot stacks under rollback (EMBER_EFFECTS_ROLLBACK.md 8.d; the in-game lab, 2026-12-03).
//
// A Vfx::Impl::Container keeps its pooled objects' slots in a stack it does not record: 8-byte entries {object, its
// shared_ptr control block} at +0x464, the next free index (int16) at +0x864, the capacity (int16) at +0x868; the free
// region is [index, capacity). A spawn (Container slot 11, S 0x87C960) takes entry[index++]; the reclaim (slot 14) and
// the restore (slot 7) give a slot back with `entry[--index] = object` (IDA, Steam). The container's memento copies the
// objects' arena only, and its restore gives back the slots of the objects born after the frame in list order, which is
// spawn order: two objects spawned in one update come back reversed, so the replay's spawns take each other's slots and
// the arena differs from the first play's (the desktop synctest, ELV/0, frame 977: two slots' words swapped in
// Vfx::Impl::Container #0). And a reclaim inside the window gives a slot back that the frame before it still held.
//
// So each save keeps every container's free region (which objects, in which order) and a restore puts it back: the
// entries are permuted, never written anew, so every control block keeps its count. An object a reclaim gave back after
// the frame (VfxReclaim's owed kill) leaves the free region and is given back again by the replay of that reclaim
// (GiveBack), as the first play did. Game memory is read and written directly (the containers live for the battle).
// Runs where nothing else touches the stacks: Save and Restore on the game thread between updates, GiveBack inside the
// container's own reclaim. Includes: game/ only.

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/battle/BattleObjects.hxx"
#include "game/battle/EffectBuild.hxx"

namespace sfxt::game {

namespace vfx_slots {
constexpr std::size_t kEntries = 0x464, kNextFree = 0x864, kCapacity = 0x868, kEntrySize = 8;
constexpr std::size_t kMaxCapacity = 128; // the game's containers hold 128 at most
} // namespace vfx_slots

struct VfxSlotsRestore {
	int containers = 0; // free regions put back
	int unknown = 0;    // a saved container gone, or a saved free object no longer in its stack: left as it was
};

class VfxSlots {
public:
	static constexpr std::size_t kMaxContainers = 32;

	VfxSlots();

	// Every container of the battle `s`, saved for `frame` (into the ring slot frame % kRollbackWindowFrames).
	void Save(std::uint32_t frame, const BattleSystem& s);
	// The state saved for `frame` back, after the containers' own restore. Unsaved or overwritten: nothing written.
	VfxSlotsRestore Restore(std::uint32_t frame);
	// The replay of a reclaim gives `object`'s slot back as the first play did (its entry moved to the free region's top).
	void GiveBack(std::uintptr_t container, std::uintptr_t object);
	void Clear();

private:
	struct Container {
		std::uintptr_t address = 0;
		std::uint16_t nextFree = 0, capacity = 0;
		std::array<std::uintptr_t, vfx_slots::kMaxCapacity> objects{}; // every entry's object, index order
	};
	struct Frame {
		std::uint32_t frame = 0;
		bool saved = false;
		std::size_t count = 0;
		std::array<Container, kMaxContainers> containers{};
	};

	std::vector<Frame> ring_;
};

} // namespace sfxt::game
