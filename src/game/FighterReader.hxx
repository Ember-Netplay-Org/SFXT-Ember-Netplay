#pragma once

// A fighter of the battle as Ember's frame meter reads it (docs/design/EMBER_TRAINING.md, "The frame meter"): typed reads
// of game memory after an update, nothing written, nothing called. Read in the game, 2026-12-04 (Community, the first
// Training runs: every update of both points logged):
//   - each side's fighter on point: a Chara::Detail::Actor whose +0x1BCC is set (Actor vf29; the partner's is 0), its
//     side at +0x1A90 (vf17: 0 side 1, 1 side 2);
//   - its state: the class of the state its Chara::Detail::StateMachine is in (the actor's +0x3690 shared_ptr, current
//     state at +8), matched against the state classes' vftables (BattleAddresses group fighterStates);
//   - hitstop and the game's freezes: the actor's first timer (ActorTimers.hxx: +0x70 elapsed, +0x74 its length, +0x78
//     expired), which a hit sets to its hitstop on both fighters (a jab: 12 frames, 16.16) and counts down to expired.
// Whether an attack's boxes are out is not read: the attack holder's flags (ActionComponent +0x90 +0x98) are reset to
// 0xC000 before any read after the update, and the box vectors (+0x1EA0, +0x1FF8) are empty then too. Game thread.
// Includes: the C++ library alone.

#include "BattleAddresses.hxx"

#include <array>
#include <cstdint>
#include <optional>

namespace sfxt::game {

// The state classes of Chara::Detail, one each.
enum class FighterState {
	Stand, Crouch, StandToCrouch, CrouchToStand, Takeoff, Jump, Landing, TurnStand, TurnCrouch, TurnWalk, Forward, Backward, Dash,
	Backdash, GuardStand, GuardCrouch, Guard, Skill, Hit, Blow, Bound, Down, RiseNeutral, RiseForward, RiseBack, Sequence, Assault,
	RingIn, RingOut
};
constexpr std::size_t kFighterStates = 29;
static_assert(kFighterStates == static_cast<std::size_t>(FighterState::RingOut) + 1, "one table row per state class");
const char* Describe(FighterState state);

struct FighterFrame {
	bool valid = false;            // a point fighter of this side was found in a state the table has
	FighterState state = FighterState::Stand;
	bool frozen = false;           // its first timer runs: hitstop, or a freeze of the game's
	const void* actor = nullptr;   // which fighter is on point (a tag changes it)
};

class FighterReader {
public:
	explicit FighterReader(const BattleAddresses& addresses, const void* image = MainImage());
	// The state of the fighter `actor` is in; none when its state machine holds no state of a class the table has.
	std::optional<FighterState> StateOf(const void* actor) const;
	// Each side's fighter on point (side 1, side 2) in the battle System `system`.
	std::array<FighterFrame, 2> Read(void* system) const;

private:
	std::array<std::uintptr_t, kFighterStates> states_{};
	const BattleAddresses* addresses_;
	const void* image_;
};

} // namespace sfxt::game
