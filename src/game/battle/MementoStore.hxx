#pragma once

// The engine's own per-object memento rings, driven as GGPO's save and load (docs/design/EMBER_ROLLBACK_CORE.md sections
// 2.2 and 2.3). Every battle actor and director records itself into its own ring with slot 6 and restores the newest entry
// with an id with slot 7; the rings, their memory and their cursors are the engine's. So this is a set of functions over a
// BattleSystem view, with no state of its own: the caller (GameBattle) keeps the key each save slot used and hands the
// same key to the load. Nothing here allocates. Game thread only.
//
// THE FRAME KEY. lo = the GGPO frame (unique along the timeline; a resimulated frame's save is a newer entry with the same
// id, which FindById prefers). hi = the spawn clock read after the frame's update, MINUS ONE. Why, from the code (Steam
// database; the same code in the Community exe, both read for package B2):
//
//   - hi is semantic: Vfx::Impl::Container's restore (slot 7, S 0x87BAE0 / C 0x876910) keeps a live Vfx object only
//     while its spawn id <= (int)hi (`cmp eax,[ecx+4]; jle`, S 0x87BB64), killing the rest before it copies its arena
//     back. Its arena only holds state for objects that existed at the record, so an object it keeps that was born
//     after the record has no state behind it (the effect pool restore then frees its effect under it: a dangling
//     pointer), and an object it kills that existed at the record is a lost effect.
//   - The spawn id is the spawn clock at spawn time: Container slot 11 (S 0x87C960) stamps each new object with
//     ActorMediator slot 19, which returns Input::Detail::Director +0x58, the current input frame (BattleSystem::
//     SpawnClock reads the same word). The input director's slot 10 (S 0x828C10 / C 0x823A20) increments it once per
//     substep of System::Update (S 0x831140 / C 0x82BF50), in the directors' slot-10 pass, after the actors' updates
//     (slot 8) and the pre job list (VfxDelete, VfxPre). RoundStart sets it to 0; pause bits (KO freeze, slow motion)
//     skip the substep and so freeze it.
//   - So the objects spawned by the update that just ran carry clock - 1, and the next update's spawns carry clock (the
//     value read now). hi = clock - 1 keeps exactly the first and kills exactly the second. hi = clock (the first design)
//     keeps the next update's spawns: the dangling case. FRaccie's {frame, 0} killed every object spawned after the
//     round's first frame at every rollback.
//   - The engine's own record agrees: the same slot 10 records every object (DirectorMediator slot 26, S 0xB5FC30) under
//     {rounds played, D+0x58} BEFORE its increment, i.e. under clock - 1 as read after the update, and its replay
//     (S 0x82A440, DirectorMediator slot 31) restores {key, from} and then sets D+0x58 = from + 1, the clock that state
//     had after its update. The native rollback is the online director's only (it records when D+0x2010C is set, in
//     mode 2, or every 600 frames of a replay); offline nothing records.
//   - The rule errs only one way. Spawns after the increment (the directors after Input in the slot-10 pass, the actors'
//     slot 9 and the post job list VfxPost, S 0x8313FF) and spawns on an update the pause bits froze carry the clock of
//     the next substep: a restore to that frame kills them (an effect lost, never a dangling one). Whether any spawn
//     happens there is experiment X1's (EMBER_ROLLBACK_CORE.md section 9).
//
// A round restart (DirectorMediator slot 16 sets control +0x10; the next System::Update runs every object's slot 5 first)
// invalidates every ring at once (each entry's id becomes {-1, -1}, the cursor 0) and resets the clock to 0, so no key
// from before it is held any more: MementosHold says so and the load is refused.

#include <array>
#include <cstddef>
#include <cstdint>

#include "game/battle/BattleObjects.hxx"

namespace sfxt::game {

// The key the state after the update that just ran is recorded under (the rule above). spawnClock is
// BattleSystem::SpawnClock() read now.
constexpr FrameKey FrameKeyAfterUpdate(std::uint32_t ggpoFrame, std::int32_t spawnClock) {
	return FrameKey{ggpoFrame, static_cast<std::uint32_t>(spawnClock - 1)};
}

// Slot 6 on every object of both maps under FrameKeyAfterUpdate(ggpoFrame, s.SpawnClock()); returns that key.
FrameKey RecordMementos(const BattleSystem& s, std::uint32_t ggpoFrame);

// Slot 7 on every object with `key`, except the sound Actor: its record saves nothing and its restore stops every real
// sound started after hi, which the stubbed sounds of a resimulation never start again (R12, FRaccie's System.cxx).
// An object without an entry for the key runs its own "not saved" rule (slot 4 with no memento): objects born after the
// frame die. Returns whether a sound Actor was met (one is expected in every battle).
struct MementoRestore {
	int objects = 0;
	bool soundActorSkipped = false;
};
MementoRestore RestoreMementos(const BattleSystem& s, FrameKey key);

// The rings every director keeps, as the checks below read them: every director's key that is initialised.
enum class RingStatus { Ok, NoDirectors, Uninitialised, TooShallow };
struct RingCheck {
	RingStatus status = RingStatus::Ok;
	std::uintptr_t vtable = 0;   // the first director that failed
	std::uint32_t capacity = 0;  // its ring's capacity
};
constexpr std::uint32_t kMinimumRingDepth = 16; // GGPO reaches 9 entries back (MAX_PREDICTION_FRAMES + 1)
const char* Describe(RingStatus status);

// Right after a RecordMementos: every director's ring is made and at least kMinimumRingDepth deep (offline they are 50,
// sized from the battle's online flag at the first record).
RingCheck CheckMementoRings(const BattleSystem& s);

// Every director's ring still holds `key` (a read-only scan: no cursor moves). False after a round restart.
bool MementosHold(const BattleSystem& s, FrameKey key);

// The ring of every director whose key offset is known (Time, Match, Rank, Replay, Training, View, BlackOut, and the
// Input director's Detail::Director). The offsets are the ones each class's slot 4 clears, the same in both exes (Time
// +0x58, Match +0x1CC, Rank +0x118, Replay +0x68, Training +0x1DC, View +0x11C, BlackOut +0x80, Input::Detail::Director
// +0x2012C). A battle has one director of each class.
struct DirectorKey {
	void* director;
	GameMementoKey* key;
};
struct DirectorKeys {
	std::array<DirectorKey, 8> items{};
	std::size_t count = 0;
	const DirectorKey* begin() const { return items.data(); }
	const DirectorKey* end() const { return items.data() + count; }
};
DirectorKeys FindDirectorKeys(const BattleSystem& s);

} // namespace sfxt::game
