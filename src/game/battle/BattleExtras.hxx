#pragma once

// The gap list (docs/design/EMBER_ROLLBACK_CORE.md section 2.4): the state no memento holds, saved with each frame into
// preallocated slots and written back on a load, after the mementos. E1-E9 and E12 of the table; E10 is FlowState, E11
// (the replay recorder) is dropped and only checked idle at Bind.
//
//   E1  Input::Detail::Director +0x10..+0x100: pads, frames (the spawn clock +0x58 among them), masks, mode
//   E2  every fighter's tail +0x1C30..+0x3720, its heap-holding words left live (FighterTail.hxx). On load the
//       restored bone map also puts the native memento's pose back into the fighter's model.
//   E3  every fighter's motion controller (ActionComponent +0x5C0..+0xEB0), the Action shared_ptr +0x8B4 left live
//   E4  the actor timers +0x60..+0xA4 of every fighter and of every projectile alive at the save (ActorTimers.hxx)
//   E5  the time state's round record (+0x1F4, +0x200, +0x208..+0x3CC, +0x4C8..+0x504) and each team's +0x40..+0x80
//   E6  the update control's battle state (System +0x54, words [4]..[15], +0x10..+0x40): the restart request, the pause
//       mask and release, the slow motion's counter, divider and flags (the substep runs once every divider + 1
//       updates), and the words between
//   E7  the Match director's freeze latch +0x1E4
//   E8  every fighter's voice component +0x170..+0x178 (Community; Steam has no getter for it)
//   E9  every EmRandom seed embedded in an object of a SEED row's class (BattleAddresses.inc), a seed only while the
//       EmRandom vftable precedes it (RngSeeds.hxx)
//   E12 the battle camera (Camera::Detail::Actor, no memento): its easing and motion state +0x74..+0x128 and its three
//       EmCamera objects (+0x54, +0x5C, +0x64; 0xE0 bytes each, all plain floats past the vftable: view, projection,
//       position, target, fov, aspect, dirty flags). Its update runs in every simulated update and eases from its own
//       last output, and View::Director copies its view and projection into its memento each update, so without this
//       a replay stepped the camera again from where the first play left it: the picture snapped at every rollback (the
//       in-game synctest, MSR/0, N = 1, 2026-12-04: View::Director's matrices differed after 2091 of 2093 replays, up to
//       0.395). The shared_ptr pair at +0x6C (the current camera, the third one, set every update) stays live. Optional:
//       a battle without a camera binds without it.
//
// The owners of E1-E3 and E5-E8 live for the whole battle and are found once, at Bind. Projectiles and seed-holding
// objects come and go, so their regions are found again at each Save, inside the slot's preallocated capacity (a
// save that does not fit fails whole, never in part). A region
// whose owner is no longer in the System's maps (or is another object at the same address) is skipped at the restore and
// counted. After Bind nothing allocates. Game thread only.
//
// Re-implemented from FRaccie's src/sfxt/Sidecar.cxx (ForEachExtra, RecordExtra, RestoreExtra, the pad window) and
// System.cxx (SnapshotRng, RestoreRng); MIT, see LICENSE.

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "game/battle/BattleObjects.hxx"
#include "game/battle/EngineCalls.hxx"

namespace sfxt::game {

// E1's window in Input::Detail::Director: past its pointers (+0x4..+0xC), up to its rings (+0xB4, the memento). PadIo
// leaves it as it found it when it reads a pad outside the simulation.
constexpr std::size_t kInputWindowBegin = 0x10, kInputWindowEnd = 0x100;

// E3's block, the motion controller inside a fighter's ActionComponent, and the Action shared_ptr in it that a restore
// leaves live (ActionComponent offsets). The shared_ptr is the controller's +0x8B4 (FRaccie's kMotionAction counts from
// the block: Sidecar.cxx `p + kMotionAction`, p = action + 0x5C0), so ActionComponent +0xE74; two copies hold different
// heap pointers there from the intro on (EMBER_DETERMINISM.md, cause C2).
constexpr std::size_t kMotionBegin = 0x5C0, kMotionEnd = 0xEB0, kMotionAction = kMotionBegin + 0x8B4, kMotionActionSize = 8;

enum class RegionKind : std::uint8_t {
	Plain,        // copied back as it was saved
	FighterTail,  // copied back except its live words
	Motion,       // copied back except the current Action shared_ptr
	EmbeddedSeed, // written back only where an EmRandom still holds it
	Camera,       // the camera actor's state: copied back as it was saved
	CameraAim,    // its motion's aim (+0xE0..+0x100): the same, masked whole (HashMasks)
	CameraLens,   // one of its two source EmCameras (+0x54, +0x5C): the same, with masks of their layout (HashMasks)
	ShownLens,    // the EmCamera shown (+0x64): the same, with the lens masks and those of its aimed view (HashMasks)
};

// Which row of the gap list a region is (the table above), for names in dumps and synctest reports.
enum class ExtraPart : std::uint8_t {
	InputWindow, FighterTail, Motion, ActorTimers, TimeState, UpdateControl, FreezeLatch, Voice, Seed, Camera, SoundHolder
};
constexpr std::size_t kExtraParts = static_cast<std::size_t>(ExtraPart::SoundHolder) + 1;
const char* Describe(ExtraPart part);

struct ExtraRegion {
	RegionKind kind;
	void* owner;               // the map object it belongs to; null for the System's own control struct
	std::uintptr_t ownerVtable;
	std::uint8_t* at;
	std::uint32_t size;
	std::uint32_t offset;      // of its saved bytes in the slot
	ExtraPart part = ExtraPart::InputWindow;
};

// One slot's save as the hash and dumps read it: the regions Saved(slot) lists and the bytes their offsets index.
struct ExtrasImage {
	std::span<const ExtraRegion> regions;
	std::span<const std::uint8_t> bytes;
};

enum class ExtrasBind {
	Bound,
	NoInputDirector,
	NoControl,
	NoMatchDirector,
	NoTimeDirector,
	NoTimeState,
	NoFighters,
	NoActionComponent,
	ReplayRecording, // offline Versus records nothing: a recording slot means a battle we do not know
};
const char* Describe(ExtrasBind result);

enum class ExtrasSave { Saved, TooManyRegions };

struct ExtrasRestore {
	bool saved = true;   // false: the slot holds no complete save (never written, or its Save failed); nothing written
	int regions = 0;     // written back
	int ownersGone = 0;  // skipped: the owner left the maps since the save
	int liveWordsKept = 0; // fighter tail windows whose saved words differed from the live ones (left live)
	int seedsMoved = 0;  // seeds whose word no longer follows an EmRandom vftable (left alone)
};

class BattleExtras {
public:
	// Room per slot for the regions found again at each save (projectile timers and seeds; a 1v1 has a handful of each).
	static constexpr std::size_t kMaxFoundRegions = 512;

	explicit BattleExtras(EngineCalls& engine);

	// Finds the battle-long owners, sizes `slots` slots and checks the replay recorder idle. Anything but Bound refuses
	// netplay for the battle. A second Bind replaces the first.
	ExtrasBind Bind(const BattleSystem& s, int slots);
	void Unbind();

	ExtrasSave Save(int slot, const BattleSystem& s);
	// Requires RestoreMementos for this frame first: E2 rebuilds the model from that actor pose.
	ExtrasRestore Restore(int slot, const BattleSystem& s);

	// What Save(slot) wrote, in order, and each region's bytes (hashing in the Local scope, dumps).
	std::span<const ExtraRegion> Saved(int slot) const;
	std::span<const std::uint8_t> SavedBytes(int slot, const ExtraRegion& region) const;
	ExtrasImage Image(int slot) const;

	// E1's owner, for PadIo.
	std::uint8_t* InputDetail() const { return inputDetail_; }
	// E5's owner, the battle's time state (its teams' result counters: TeamResults.hxx); null while unbound.
	const std::uint8_t* TimeState() const { return timeState_; }

private:
	struct Slot {
		std::vector<ExtraRegion> regions;
		std::vector<std::uint8_t> bytes;
		bool complete = false;
	};
	ExtrasBind FindOwners(const BattleSystem& s);
	void AddFixed(ExtraPart part, RegionKind kind, void* owner, std::uint8_t* at, std::size_t size);
	bool Append(Slot& slot, ExtraPart part, RegionKind kind, void* owner, std::uint8_t* at, std::size_t size);
	bool AppendSeeds(Slot& slot, const BattleSystem& s, void* object);

	EngineCalls* engine_;
	std::vector<ExtraRegion> fixed_; // offsets from 0, in save order
	std::size_t fixedBytes_ = 0;
	std::vector<Slot> slots_;
	std::uint8_t* inputDetail_ = nullptr;
	const std::uint8_t* timeState_ = nullptr;
};

} // namespace sfxt::game
