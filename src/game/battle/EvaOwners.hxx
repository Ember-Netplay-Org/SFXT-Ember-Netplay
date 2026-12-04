#pragma once

// The orphan audit (EMBER_EFFECTS_ROLLBACK.md 4.3's safety net and 9.5 item 3; R2's "eva: orphans 0"): every live Eva
// effect (an EmEffectEcb on the manager's live-effect list) must have exactly one owner, and every owner's effect must
// be live. The owners are the components that hold an effect (BattleAddresses objects.vfxParticleVisual and
// objects.decorFxParticle):
//   - a Vfx object's ParticleVisualComponent, its Ecb at +0x108 (S 0x86FC50 sets it, 0x870290 draws through it), for
//     every object on a Vfx container's live lists or in its pending vector (a dead object the reclaim holds is listed
//     and keeps its effect);
//   - a stage effect actor's (DecorFx::Detail::Actor) ParticleComponent, its Ecb at +0x14 (S 0xB11B90).
// An actor's components are its std::vector<shared_ptr<Component>> at +0x38 (XG::SFTK::Actor::vf1 walks it).
// The live list's links are {next, prev} at Ecb +4 and point at each other's links; its sentinel is the manager's +0x58
// (EmEffect::vf6 unlinks this way).
//
//   - the stage: an effect whose Ecb EffectState holds as the stage's (made by the live-only stage code: EffectState's
//     LiveOnlyScope tags it, a free clears the tag). Lua Effect.Create keeps such effects in its own registry (a std::map by
//     name at S global 0x11CC838), so no stage effect actor is in the System's maps (stageActors 0 on ELV and UWZ, 12-03)
//     and ELV/0 met up to 54 live effects no Vfx object holds: they are these.
//
// An orphan is a live effect no owner holds: nothing will tick, draw or free it again (a restore that brought back an
// effect whose owner had been reclaimed). A shared effect has two owners; a dangling owner holds an effect that is not
// live. Reads the game, writes nothing, calls nothing. Game thread, between updates.

#include <cstddef>
#include <cstdint>

#include "game/battle/BattleObjects.hxx"
#include "game/battle/EffectState.hxx"

namespace sfxt::game {

struct EvaOwnership {
	int live = 0;         // effects on the live list
	int owners = 0;       // owning components found (Vfx particle visuals and stage effect particles)
	int stageOwners = 0;  // of them, the stage effects'
	int stageActors = 0;  // stage effect actors found in the System's maps
	int stageHeld = 0;    // live effects no component holds that EffectState holds as the stage's
	int orphans = 0;      // live effects no owner holds
	int shared = 0;       // live effects two or more owners hold
	int dangling = 0;     // owners whose effect is not on the live list
	bool readable = true; // false: the live list or a container's list did not walk (the counts are partial)
	bool Clean() const { return readable && orphans == 0 && shared == 0 && dangling == 0; }
};

// `evaManager`: the loaded address of the XG::Eva::EmEffect object (EffectBuild::evaManager); `pools`: the battle's pool
// snapshot, whose stage entries own their effects (null: none does, every such effect is an orphan).
EvaOwnership AuditEvaOwners(const BattleSystem& s, std::uintptr_t evaManager, const EffectState* pools);

} // namespace sfxt::game
