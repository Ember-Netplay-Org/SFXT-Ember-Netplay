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
// The game's native replay sets no flag presentation code reads (design 8.h), so "re-simulated" is the frame driver's
// (SimFrame::Replaying); BattleEffects detours the shared update and asks RoleOf.
namespace sfxt::game {

enum class ResimRole {
	Simulate,       // runs in every update, re-simulated ones included
	LiveFramesOnly  // pure presentation with no rollback state: skipped while a frame is re-simulated
};

constexpr ResimRole RoleOf(GameAddress vftable, const EffectBuild& build) {
	return vftable == build.decorActorVftable ? ResimRole::LiveFramesOnly : ResimRole::Simulate;
}

} // namespace sfxt::game
