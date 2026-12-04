#pragma once

#include <cstdint>

#include "game/BattleAddresses.hxx"
#include "game/battle/GameMemory.hxx"

// What the effect rollback modules need of the running exe (design 6.2, 7 and 8.g), resolved from the battle address
// table (BattleAddresses.inc, the one source of truth for both builds), and the rollback window they share.
namespace sfxt::game {

struct EffectBuild {
	GameAddress evaManager;        // the XG::Eva::EmEffect object (EffectState)
	GameAddress evaManagerVftable; // its vftable, checked by EffectState::Open
	GameAddress decorActorVftable; // XG::SFTK::Battle::Decor::Detail::Actor (PresentationActors)
	GameAddress fieldActorVftable; // XG::SFTK::Battle::Field::Detail::Actor (PresentationActors)
};
// DecorFx::Detail::Actor is deliberately not in it: it simulates (design 8.c).

// The table's four addresses in the image loaded at `image`.
inline EffectBuild EffectBuildFor(const BattleAddresses& a, const void* image) {
	const auto at = [image](std::uintptr_t va) { return static_cast<GameAddress>(reinterpret_cast<std::uintptr_t>(Resolve(va, image))); };
	return {at(a.effects.manager.va), at(a.effects.managerVtable.va), at(a.objects.decorActor.va), at(a.objects.fieldActor.va)};
}

// The frames a restore can reach. GGPO keeps GGPO_MAX_PREDICTION_FRAMES + 2 = 10 states and the synctest at most
// SyncTester::kMaxDistance + 2; 16 covers both. EffectState keeps this many frames and refuses older ones; VfxReclaim
// holds a death this long.
constexpr std::uint32_t kRollbackWindowFrames = 16;

} // namespace sfxt::game
