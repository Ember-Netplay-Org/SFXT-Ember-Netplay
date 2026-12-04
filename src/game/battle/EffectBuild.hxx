#pragma once

#include <cstdint>

#include "game/BattleAddresses.hxx"
#include "game/battle/GameMemory.hxx"
#include "game/battle/RollbackWindow.hxx"

// What the effect rollback modules need of the running exe (design 6.2, 7 and 8.g), resolved from the battle address
// table (BattleAddresses.inc, the one source of truth for both builds), and the rollback window they share.
namespace sfxt::game {

struct EffectBuild {
	GameAddress evaManager;        // the XG::Eva::EmEffect object (EffectState)
	GameAddress evaManagerVftable; // its vftable, checked by EffectState::Open
	GameAddress decorActorVftable; // XG::SFTK::Battle::Decor::Detail::Actor (PresentationActors)
	GameAddress fieldActorVftable; // XG::SFTK::Battle::Field::Detail::Actor (PresentationActors)
	GameAddress decorFxActorVftable; // XG::SFTK::Battle::DecorFx::Detail::Actor (PresentationActors)
	GameAddress traceEngine;         // the XG::Eva::EmTraceEngine object (TraceState)
	GameAddress traceEngineVftable;  // its vftable, checked by TraceState::Open
};

// The table's five addresses in the image loaded at `image`.
inline EffectBuild EffectBuildFor(const BattleAddresses& a, const void* image) {
	const auto at = [image](std::uintptr_t va) { return static_cast<GameAddress>(reinterpret_cast<std::uintptr_t>(Resolve(va, image))); };
	return {at(a.effects.manager.va), at(a.effects.managerVtable.va), at(a.objects.decorActor.va), at(a.objects.fieldActor.va),
	        at(a.objects.decorFxActor.va), at(a.effects.traceEngine.va), at(a.effects.traceEngineVtable.va)};
}

} // namespace sfxt::game
