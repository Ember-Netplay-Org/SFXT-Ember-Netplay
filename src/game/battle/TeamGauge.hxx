#pragma once

// The team's Cross Gauge, in the StatusComponent saved by the battle.
// Co-op drills and the synctest use the same fill, including on resimulation.
#include "game/battle/ActorComponents.hxx"
#include "game/battle/BattleObjects.hxx"

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace sfxt::game::gauge {

constexpr std::int32_t kBar = 400 << 16;
constexpr std::size_t kCurrent = 0x30, kCap = 0x34;

constexpr std::int32_t Full(std::int32_t cap) {
	return cap > 0 ? (std::min)(cap, 3 * kBar) : 3 * kBar;
}

template <class F> void ForEachTeam(const BattleSystem& s, F&& visit) {
	const std::uintptr_t status = s.Resolved(s.Addresses().objects.teamStatus);
	if (!status) return;
	int team = 0;
	s.ForEachActor([&](void* actor) {
		if (team >= 2 || !s.Is(actor, s.Addresses().objects.teamActor)) return;
		if (const auto component = actor_components::FirstOfClass(reinterpret_cast<std::uintptr_t>(actor), status))
			visit(team, component);
		++team;
	});
}

inline void Fill(const BattleSystem& s) {
	ForEachTeam(s, [](int, std::uintptr_t status) {
		const auto full = Full(actor_components::Word<std::int32_t>(status, kCap));
		std::memcpy(reinterpret_cast<void*>(status + kCurrent), &full, sizeof full);
	});
}

} // namespace sfxt::game::gauge
