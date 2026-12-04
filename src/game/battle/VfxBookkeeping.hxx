#pragma once

// The Vfx containers' bookkeeping under rollback (EMBER_EFFECTS_ROLLBACK.md 8.d; the in-game lab, 2026-12-03): what a
// Vfx::Impl::Container keeps beside its objects' arena, which its memento does not copy (VfxContainer.hxx has the
// layout). Each save keeps it for every container and a restore puts it back, after the containers' own restore:
//
//   - The free-slot stack. A spawn takes entry[next free++]; the reclaim and the restore give a slot back with
//     entry[--next free] = object. The memento's restore gives the slots of the objects born after the frame back in list
//     order, which is spawn order: two objects spawned in one update come back reversed, so the replay's spawns took
//     each other's slots and the arena differed from the first play's (desktop synctest, ELV/0, frame 977: two slots'
//     words swapped in Vfx::Impl::Container #0). A reclaim inside the window gives a slot back that the frame before it
//     still held. The saved free region (which objects, in which order) is put back, each entry written as the game
//     writes one (the container's own shared_ptr of the object, counts moved). The entries below next free are history:
//     a spawn copies its entry and leaves it, a give-back overwrites the next one down, so they neither list the taken
//     slots nor name every object; nothing reads them. An object a reclaim gave back after the frame (VfxReclaim's owed
//     kill) leaves the free region and is given back again by the replay of that reclaim (GiveBack).
//   - The list toggle and the high-water index: which of the two live lists the next listed object joins, flipped by
//     every listing, so a replay after a restore would list objects into the other list and walk them (reclaim, update)
//     in another order.
//   - The group records: rings of four objects whose kind limits how many play at once, each with a count and a next
//     index; a listing that finds a ring full kills its oldest, the reclaim drops dead ones from the count and erases an
//     empty record. Their shared_ptrs are moved with the counts kept right: every object named is one of the container's
//     own, held for the container's life by its owner array, so no count moved here reaches zero.
//
// Game memory is read and written directly (the containers live for the battle). Runs where nothing else touches the
// containers: Save and Restore on the game thread between updates, GiveBack inside the container's own reclaim.
// Includes: game/ only.

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/battle/BattleObjects.hxx"
#include "game/battle/EffectBuild.hxx"
#include "game/battle/VfxContainer.hxx"

namespace sfxt::game {

struct VfxBookkeepingRestore {
	int containers = 0;  // put back
	int laidOut = 0;     // a saved container's capacity or stack no longer as saved: left as it was
	int freeMissing = 0; // a saved free object not one of the container's own: the stack left as it was
	int groups = 0;      // group records that do not fit or name an object not the container's: left as they were
	int Unknown() const { return laidOut + freeMissing + groups; }
};

class VfxBookkeeping {
public:
	static constexpr std::size_t kMaxContainers = 32, kMaxGroups = 16;

	VfxBookkeeping();

	// Every container of the battle `s`, saved for `frame` (into the ring slot frame % kRollbackWindowFrames).
	void Save(std::uint32_t frame, const BattleSystem& s);
	// The state saved for `frame` back, after the containers' own restore. Unsaved or overwritten: nothing written.
	VfxBookkeepingRestore Restore(std::uint32_t frame);
	// The replay of a reclaim gives `object`'s slot back as the first play did (its entry moved to the free region's top).
	// False: its slot is free already (or the stack is not plausible), nothing written.
	bool GiveBack(std::uintptr_t container, std::uintptr_t object);
	void Clear();

private:
	struct Container {
		std::uintptr_t address = 0;
		std::uint16_t nextFree = 0, highWater = 0, capacity = 0, listToggle = 0;
		std::array<std::uint32_t, vfx_container::kMaxCapacity> free{}; // every stack entry's object, index order
		std::size_t groupCount = 0;
		std::array<VfxGroup, kMaxGroups> groups{};
	};
	struct Frame {
		std::uint32_t frame = 0;
		bool saved = false;
		std::size_t count = 0;
		std::array<Container, kMaxContainers> containers{};
	};

	static bool RestoreFreeStack(VfxContainerView& view, const Container& saved);
	static bool RestoreGroups(VfxContainerView& view, const Container& saved);

	std::vector<Frame> ring_;
};

} // namespace sfxt::game
