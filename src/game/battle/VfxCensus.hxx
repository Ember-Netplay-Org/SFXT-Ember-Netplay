#pragma once

// A read-only count of the battle's Vfx objects (EMBER_EFFECTS_ROLLBACK.md 1.3; the rollback core's X1 lines, the lab's
// presentation checks): every Vfx::Impl::Container in the System's maps and the objects on its two live lists (+0x87C and
// +0x888, MSVC std::list<shared_ptr<Object>>, {head, size}), with how many carry a spawn id (the object's slot 13, what Container slot 7
// compares with a restored key's high word) above a given high word. Calls the objects' spawn id getter (game code that
// only reads); writes nothing. Game thread only.

#include <cstdint>

#include "game/battle/BattleObjects.hxx"

namespace sfxt::game {

struct VfxCensus {
	int containers = 0;
	int listed = 0;        // objects on the live lists
	int above = 0;         // of them, spawned after `hi` (spawn id > (int)hi)
	bool readable = true;  // false: a list did not walk as an MSVC std::list (the counts are partial)
};

VfxCensus CountVfx(const BattleSystem& s, std::int32_t hi);

} // namespace sfxt::game
