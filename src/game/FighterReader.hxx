#pragma once

// A fighter of the battle as Ember's frame meter reads it (docs/design/EMBER_TRAINING.md, "The frame meter"): typed reads
// of game memory after an update; the one write is the reference a component getter adds, given back at once (Borrowed).
// Read in the game, 2026-12-04 (Community, the first Training runs):
//   - each side's fighter on point: a Chara::Detail::Actor whose +0x1BCC is set (Actor vf29; the partner's is 0), its side
//     from its chara index (+0x1C30, vf15: side * 2 + member), its facing at +0x1A90 (vf17, 1 facing left: S 0x8D54A0, which
//     the turn states call; the first meter read this word as the side, which swapped the sides when they crossed);
//   - its state: the class of the state its Chara::Detail::StateMachine is in (the actor's +0x3690 shared_ptr, current
//     state at +8), matched against the state classes' vftables (BattleAddresses group fighterStates);
//   - hitstop and the game's freezes: the actor's first timer (ActorTimers.hxx: +0x70 elapsed, +0x74 its length, +0x78
//     expired), which a hit sets to its hitstop on both fighters (a jab: 12 frames, 16.16) and counts down to expired;
//   - its move's hitbox timeline (ActionFrame): the action engine its ActionComponent runs (component +0x580, the
//     shared_ptr Action::Component vf85 hands out; the engine's state at +4), the script and frame it plays, and the
//     script's attack-box commands with their frames (ReadActionScript). The one game call: the component getter, once
//     per fighter per battle (BattleAddresses components.actionComponent);
//   - each projectile with a script and its owner's chara index (ProjectileFrame), so a projectile is its thrower's
//     alone (the first meter credited one to both sides).
// Game thread. Includes: the C++ library alone.

#include "BattleAddresses.hxx"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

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

// An action script as the game's interpreter runs it (S 0x809710 / C 0x804510; S 0x4784B0): an int16 header {h0, h1,
// interrupt, total} at +0, the command groups' count at +0x18 and their offset from the script at +0x1C. A group is 12
// bytes: its type (int8 at +0), its commands' count (int16 at +2), the offset from the group to their frame ranges
// ({int16 start, int16 end} each: the command runs on start <= frame < end) at +4, and to their records at +8. Type 7
// is the attack box (48-byte records, S 0x808FD0); a record's kind (int8 at +0x1C) 4 is no attack (the hit count skips
// it, AttackHolder vf2; so does the game's "this move attacks" scan, S 0x8EB410): left out.
struct ActionWindow {
	int start = 0, end = 0; // [start, end), script frames
	friend bool operator==(const ActionWindow&, const ActionWindow&) = default;
};
// A box command of a script, attack (type 7) or hurt (type 8): its frames, its kind (an attack record's +0x1C), and its
// rectangle in the fighter's units, {x, y, width, height} floats at +0..+0xC of the record, each axis placed from one of
// the fighter's points (int16 +0x10 for x, +0x12 for y: not 0 its point +0xD40, 0 its point +0xB80) and mirrored about it
// for a fighter facing left (S 0x88CD60, the attack boxes; S 0x88B810, the hurtboxes).
struct ScriptBox {
	ActionWindow frames;
	bool attack = false;
	int kind = 0;
	float x = 0, y = 0, width = 0, height = 0;
	bool xFromA = false, yFromA = false;
};
struct ActionScript {
	int interrupt = -1, total = -1;   // the frame it can be interrupted from, its frames (header +0x04, +0x06)
	std::vector<ActionWindow> attacks; // every attack box's frames, in the script's order (kind 4 left out)
	std::vector<ScriptBox> boxes;      // every attack and hurt box, for the hitbox viewer
};
constexpr int kAttackBoxCommand = 7, kHurtBoxCommand = 8, kNoAttackKind = 4;
constexpr std::size_t kAttackRecordBytes = 48, kHurtRecordBytes = 44, kAttackKind = 0x1C;
// Reads the script at `script` (`size` bytes may be read from it); none when its groups do not fit there.
std::optional<ActionScript> ReadActionScript(const std::uint8_t* script, std::size_t size);

// The move a fighter plays after the update.
struct ActionFrame {
	bool valid = false;
	int action = -1;  // the script's number (engine state +0x2C), -1 none
	float frame = 0;  // the script's frame (engine state +0x30, 16.16)
	ActionScript script;
};

struct FighterFrame {
	bool valid = false;            // a point fighter of this side was found in a state the table has
	FighterState state = FighterState::Stand;
	bool frozen = false;           // its first timer runs: hitstop, or a freeze of the game's
	bool facingLeft = false;
	const void* actor = nullptr;   // which fighter is on point (a tag changes it)
	ActionFrame move;
};

// A box of this frame on the fight's plane, in the game's world units: its lower left corner, its size, the depth of the
// point it was placed from, whose (side) and what (attack or hurt, the attack record's kind).
struct WorldBox {
	float x = 0, y = 0, width = 0, height = 0, z = 0;
	bool attack = false;
	int kind = 0;
	std::uint8_t side = 0;
};
// The battle camera's matrices as View::Director copies them each frame (vf9, S 0x82B850): the view at +0x70 and the
// projection at +0xB0, 16 floats each, rows first, Direct3D's (a point is multiplied from the left).
struct CameraFrame {
	bool valid = false;
	std::array<float, 16> view{}, projection{};
};

// A projectile actor with a script: the battle keeps them pooled, and one keeps its script once it has gone, so a new
// projectile is one whose script starts again (or one not seen before). Its owner is the chara index of the fighter whose
// projectile pool it came from (`owner`, side * 2 + member as a fighter's own), read where the game keeps it: the
// projectile's vf15 returns +0xB4 (S 0x57BED0, the fighter's vf15 returns its chara index +0x1C30), which the fighter's
// projectile Manager writes as it hands a pooled projectile out (Manager vf17 S 0x887E80: +0xB4 = Manager vf11, its
// +0x58, the index the Manager was made with; a projectile is made with -1 there, S 0xB552A0).
constexpr std::size_t kProjectileOwner = 0xB4;
struct ProjectileFrame {
	const void* actor = nullptr;
	int action = -1;
	float frame = 0;
	std::uint32_t owner = ~0u;
};
// The side (0, 1) of a chara index; none for an index that is no fighter's (a projectile never handed out: -1).
std::optional<std::uint8_t> SideOfCharaIndex(std::uint32_t index);
// Both points and the projectiles after an update, the boxes of every fighter on point and every projectile, and the
// camera.
struct FighterFrames {
	std::array<FighterFrame, 2> sides{};
	std::vector<ProjectileFrame> projectiles;
	std::vector<WorldBox> boxes;
	CameraFrame camera;
};

class FighterReader {
public:
	explicit FighterReader(const BattleAddresses& addresses, const void* image = MainImage());
	// The state of the fighter `actor` is in; none when its state machine holds no state of a class the table has.
	std::optional<FighterState> StateOf(const void* actor) const;
	// Each side's fighter on point (side 1, side 2) in the battle System `system`.
	FighterFrames Read(void* system);
	// Another battle: the fighters' components found in the last one are not this one's.
	void Forget() { actions_.clear(); }

private:
	const std::uint8_t* ActionComponentOf(const void* actor);
	ActionFrame MoveOf(void* actor);
	// The boxes `move` has out on its frame, placed from the actor's points `a` and `b`.
	void PlaceBoxes(const void* actor, const ActionFrame& move, std::size_t a, std::size_t b, std::uint8_t side, std::vector<WorldBox>& out);

	std::array<std::uintptr_t, kFighterStates> states_{};
	const BattleAddresses* addresses_;
	const void* image_;
	std::vector<std::pair<const void*, const std::uint8_t*>> actions_; // each fighter's ActionComponent this battle
};

} // namespace sfxt::game
