#pragma once

#include "EffectBuild.hxx"

// Which battle actors a re-simulated frame runs (design 4.5 and 8.c), replacing the sidecar's PatchDecorResim, which
// skipped every actor whose RTTI name held "Decor" and so froze the stage's effects once their Eva state is restored.
//
// Every actor updates through the shared XG::SFTK::Actor::vf1(dt) (S 0x4779C0 / C 0x478150), which runs each of its
// components' vf3(dt). Three stage classes share it:
//   - Decor::Detail::Actor: the crowd and scenery models, their motions, material scrolls and reactions. No memento,
//     not in the checksum, writes nothing gameplay reads: it runs on live frames only, which keeps it at one update
//     per displayed frame instead of d + 1.
//   - Field::Detail::Actor: the stage itself, its Lua scripts ("OnUpdate", "OnReceiveSignal", "OnReceiveMessage", ...),
//     its sound and ambient sound components; in no memento. Its scripts make and free stage effects (Lua Effect.Create,
//     DecorFx_EcbDeleter) and play the stage's sounds. Gameplay posts it signals (vf23) into a queue its next update
//     hands to "OnReceiveSignal" (S 0x89C2D0) and then empties, so a signal posted after the stage's turn in an update
//     waits for the next one: a replay of that update after a restore ran the queued signal one frame early, then posted
//     it again for the next live frame (the in-game synctest, ELV/0: a stage effect made in the replay of 1280 and again
//     in the live 1281, a stage sound in the replay of 1376 and again in the live 1377, and that sound's stub serial
//     reaching a fighter's voice handle, E8, at 1384). So the stage is presentation: its components update, its script
//     runs and its signals and messages are taken on live frames only, once per displayed frame, as in a reference run
//     (BattleEffects hooks the three script entries).
//   - DecorFx::Detail::Actor: the stage's Eva effects, made and freed by the stage's script. Presentation as well: they
//     tick on live frames only, and a restore keeps their pool entries as they are (EffectState's stage entries). Until
//     2026-12-04 they were simulated over restored pools, but the script that makes and frees them is live-only, so a
//     load behind a stage effect could not restore the pools at all (see EffectState.hxx).
// The class is told by the object's vftable from the build table (EffectBuild), compares per update: no RTTI strings.
// The game's native replay sets no flag presentation code reads (design 8.h), so "re-simulated" is the frame driver's
// (SimFrame::Replaying); BattleEffects detours the shared update and asks RoleOf.
//
// What a presentation actor does on its live frame is this machine's, not the simulation's: a sound it plays is a real
// one at once, never a stub a later restore would take back and no replay would play again (BattleSound asks
// PresentationScope::Inside). BattleEffects opens a PresentationScope around each live-only actor's update, on the
// thread that runs it.
namespace sfxt::game {

enum class ResimRole {
	Simulate,       // runs in every update, re-simulated ones included
	LiveFramesOnly  // pure presentation with no rollback state: skipped while a frame is re-simulated
};

constexpr ResimRole RoleOf(GameAddress vftable, const EffectBuild& build) {
	return vftable == build.decorActorVftable || vftable == build.fieldActorVftable || vftable == build.decorFxActorVftable
	           ? ResimRole::LiveFramesOnly
	           : ResimRole::Simulate;
}

// RAII: this thread runs a live-only actor's update.
class PresentationScope {
public:
	PresentationScope() { ++depth_; }
	~PresentationScope() { --depth_; }
	PresentationScope(const PresentationScope&) = delete;
	PresentationScope& operator=(const PresentationScope&) = delete;

	// Whether the calling thread is inside one.
	static bool Inside() { return depth_ > 0; }

private:
	static inline thread_local int depth_ = 0;
};

} // namespace sfxt::game
