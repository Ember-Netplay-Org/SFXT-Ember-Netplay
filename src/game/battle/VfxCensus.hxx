#pragma once

// A read-only count of the battle's Vfx objects (EMBER_EFFECTS_ROLLBACK.md 1.3; the rollback core's X1 lines, the lab's
// presentation checks): every Vfx::Impl::Container in the System's maps and the objects on its two live lists
// (VfxContainer.hxx), with how many carry a spawn id (the object's slot 13, what Container slot 7 compares with a
// restored key's high word) above a given high word; and one container's slot accounting. Calls the objects' spawn id
// getter (game code that only reads); writes nothing. Game thread only, or inside the container's own reclaim.

#include <array>
#include <cstdint>

#include "game/battle/BattleObjects.hxx"
#include "game/battle/VfxContainer.hxx"

namespace sfxt::game {

struct VfxCensus {
	int containers = 0;
	int listed = 0;        // objects on the live lists
	int above = 0;         // of them, spawned after `hi` (spawn id > (int)hi)
	int pending = 0;       // objects in the containers' pending vectors (spawned, not yet listed)
	bool readable = true;  // false: a list did not walk as an MSVC std::list (the counts are partial)
	// The listed objects' primary vftables (loaded addresses), the first kClasses distinct ones.
	static constexpr std::size_t kClasses = 8;
	std::array<std::uintptr_t, kClasses> classes{};
	std::size_t classCount = 0;
};

VfxCensus CountVfx(const BattleSystem& s, std::int32_t hi);

// A Vfx object's spawn id (Vfx::Impl::Actor slot 13).
std::int32_t VfxSpawnId(void* object);

// One container's slots between updates: every slot is free (once), listed or pending. A slot given back twice shows
// as a duplicate in the free region, or a listed object found free, or more slots than the capacity.
struct VfxStackAccount {
	int capacity = 0, nextFree = 0;
	int free = 0, listed = 0, pending = 0; // pending -1: not a vector
	int duplicateFree = 0, listedFree = 0;
	bool readable = false; // the stack plausible and the lists walked
	bool Balanced() const {
		return readable && duplicateFree == 0 && listedFree == 0 && free + listed + pending == capacity;
	}
};
VfxStackAccount AccountStack(const VfxContainerView& container);

} // namespace sfxt::game
