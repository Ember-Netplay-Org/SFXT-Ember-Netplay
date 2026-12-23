#pragma once

#include "game/battle/ActorTimers.hxx"
#include "game/battle/BattleObjects.hxx"

#include <cmath>
#include <cstring>

namespace sfxt::game::floor_change {

// The demo parks a fighter at the origin before placing the next lineup.
// At the same confirmed frame two copies retained slightly different X/Z
// residues up to 1.901e-6. Write the origin back to the live position so the
// actor memento and E4 both record it. Never round a moving fighter's path.
inline void SettleOrigin(void* actor) {
	auto* position = static_cast<unsigned char*>(actor) + net::kActorTimersBegin;
	float xyz[3];
	std::memcpy(xyz, position, sizeof(xyz));
	constexpr float kOriginTolerance = 0.000002f;
	if (xyz[1] == 0 && std::abs(xyz[0]) <= kOriginTolerance && std::abs(xyz[2]) <= kOriginTolerance)
		std::memset(position, 0, sizeof(xyz));
}

inline void SettleFighters(const BattleSystem& system) {
	system.ForEachActor([&](void* actor) {
		if (system.Is(actor, system.Addresses().objects.charaActor)) SettleOrigin(actor);
	});
}

} // namespace sfxt::game::floor_change
