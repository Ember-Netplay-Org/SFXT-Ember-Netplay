#pragma once

#include "EffectBuild.hxx"

// Which battle actors a re-simulated frame runs (design 4.5 and 8.c), replacing the sidecar's PatchDecorResim, which
// skipped every actor whose RTTI name held "Decor" and so froze the stage's effects once their Eva state is restored.
//
// Every actor updates through the shared XG::SFTK::Actor::vf1(dt) (S 0x4779C0 / C 0x478150). Two decor classes exist:
//   - Decor::Detail::Actor: the crowd and scenery models, their motions, material scrolls and reactions. No memento,
//     not in the checksum, writes nothing gameplay reads: it runs on live frames only, which keeps it at one update
//     per displayed frame instead of d + 1.
//   - DecorFx::Detail::Actor: the stage's Eva effects. Their state is in the restored pools, so a re-simulated frame
//     must tick them like any other effect, or every rollback would rewind them and they would stand still.
// The class is told by the object's vftable from the build table (EffectBuild), one compare per update: no RTTI strings.
// The game's native replay sets no flag presentation code reads (design 8.h), so "re-simulated" is the frame driver's.
namespace sfxt::game {

enum class ResimRole {
	Simulate,       // runs in every update, re-simulated ones included
	LiveFramesOnly  // pure presentation with no rollback state: skipped while a frame is re-simulated
};

constexpr ResimRole RoleOf(GameAddress vftable, const EffectBuild& rebased) {
	return vftable == rebased.decorActorVftable ? ResimRole::LiveFramesOnly : ResimRole::Simulate;
}

#if defined(_WIN32) && defined(_M_IX86)
using ActorUpdate = int(__thiscall*)(void* actor, float dt);
// Gives the shim the rebased build and the game's XG::SFTK::Actor::vf1 (not null), before the detour is installed.
void BindPresentationHooks(const EffectBuild& rebased, ActorUpdate update);
// Set by the frame driver around every re-simulated update (and cleared after it).
void SetResimulating(bool resimulating);
// XG::SFTK::Actor::vf1's replacement (a detour: the function is shared by every actor class, not a vftable slot).
int __fastcall ActorUpdateShim(void* actor, void* edx, float dt);
#endif

} // namespace sfxt::game
