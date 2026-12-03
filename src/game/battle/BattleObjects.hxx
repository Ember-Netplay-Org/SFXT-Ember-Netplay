#pragma once

// Views of the battle's engine objects (docs/design/EMBER_ROLLBACK_CORE.md sections 2.2 and 5.2): the battle System and
// its two object maps, the engine's memento id and memento ring, and the few System fields the state graft reads. A view
// owns nothing and keeps nothing between calls; it reads the engine's memory as it is now. Everything runs on the game
// thread. Includes: the standard library and the address table, no Windows types.
//
// Re-implemented from FRaccie's src/sfxt/Sfxt.hxx (System::ForEachObject and its map walk; MIT, see LICENSE).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "game/BattleAddresses.hxx"

namespace sfxt::game {

// The engine's memento id {lo, hi} (the 8 bytes slot 6 and slot 7 take by pointer). Our frame key has the same layout;
// MementoStore.hxx says what goes in each word.
struct MementoId {
	std::uint32_t lo = 0, hi = 0;
	friend constexpr bool operator==(MementoId, MementoId) = default;
};
using FrameKey = MementoId;

// One entry of a ring's metadata.
struct MementoRingEntry {
	std::uint32_t lo, hi;
	void* memento;
};

// GameMementoKey (0x18 bytes; S 0x47E1E0 Initialize, S 0x47E2E0 FindById): one object's ring of mementos. Initialize
// (the same code in both exes) allocates one buffer of capacity * (Size() + 12) bytes, `bytes` records that figure:
// the capacity mementos back to back, each Size() bytes (IMementoable slot 0) and constructed in place, then the
// metadata, entry i's memento being buffer + i * Size(). Every record writes the entry at the cursor, then moves it on.
struct GameMementoKey {
	void* mementoable;          // null until the object's first record of the battle
	MementoRingEntry* metadata; // `capacity` entries
	std::uint32_t capacity;     // 50 offline, 20 online
	void* buffer;               // the mementos, then the metadata
	std::uint32_t bytes;
	std::uint32_t next;         // the write cursor: the next record goes here

	bool Initialised() const { return mementoable != nullptr && metadata != nullptr && capacity != 0; }
	// The newest entry with this id, found as FindById finds it (newest first) but without its cursor move: reading
	// never changes the ring. Null when the ring does not hold the id.
	const MementoRingEntry* Newest(MementoId id) const;
	// The bytes of one memento, from the buffer's size as Initialize computed it.
	std::uint32_t MementoSize() const { return capacity ? bytes / capacity - kMetadataEntryBytes : 0; }
	// The memento the ring's last record wrote (the entry just before the cursor), if that record was under `id`; empty
	// when the ring is not made or its last record had another id (a stale ring). Reading never changes the ring.
	std::span<const std::uint8_t> JustRecorded(MementoId id) const;

	static constexpr std::uint32_t kMetadataEntryBytes = 12; // {lo, hi, memento*} in the engine's 32-bit layout
};
static_assert(sizeof(void*) != 4 || sizeof(GameMementoKey) == 0x18, "GameMementoKey is the engine's 32-bit layout");

// A class of the memento table (MementoTable*.inc): its row and the offset of its IMementoable subobject.
struct MementoClass {
	std::size_t index;
	std::size_t offset;
};

// Battle::Detail::System. Its actor manager (+0x14) and director manager (+0x1C) each keep an MSVC std::map of their
// objects (head node at manager +36; node {left, parent, right, key, value* +16, ..., isnil +25}); the update control
// struct is at +0x54, the Battle Flow scene machine at +0x24.
class BattleSystem {
public:
	// `image` is the loaded exe the table's vftable VAs resolve against.
	BattleSystem(void* system, const BattleAddresses& addresses, const void* image = MainImage());

	std::uint8_t* Raw() const { return system_; }
	const BattleAddresses& Addresses() const { return *addresses_; }

	// Every object, actors first, each map in its order (the order the engine updates them in).
	template <class F> void ForEachObject(F&& f) const {
		ForEachActor(f);
		ForEachDirector(f);
	}
	template <class F> void ForEachActor(F&& f) const { Walk(Manager(kActors), f); }
	template <class F> void ForEachDirector(F&& f) const { Walk(Manager(kDirectors), f); }

	static std::uintptr_t VtableOf(const void* object) { return *static_cast<const std::uintptr_t*>(object); }
	std::uintptr_t Resolved(Vtable v) const;
	bool Is(const void* object, Vtable v) const { return v.Present() && VtableOf(object) == Resolved(v); }
	// The first object (actors, then directors) whose primary vftable is v; null without one.
	void* Find(Vtable v) const;
	// The object is in one of the maps now, with this primary vftable (an owner that is still the same object).
	bool Contains(const void* object, std::uintptr_t vtable) const;
	// The object's class in the memento table, by its primary vftable.
	std::optional<MementoClass> MementoClassOf(const void* object) const;

	std::uint8_t* FlowMachine() const;
	std::uint8_t* Control() const;
	// Word `index` of the update control struct (System +0x54): [5]/[6] the pause mask and release, [8]..[11] the
	// substep count and the replay's words (EMBER_EFFECTS_ROLLBACK.md 8.h); 0 without a control struct.
	std::uint32_t ControlWord(std::size_t index) const;
	// Input::Detail::Director (the input director's own state: pads, frames, the rings), reached from Input::Director
	// +0x54; null without an input director.
	std::uint8_t* InputDetail() const;
	// The same, from the input director itself.
	static std::uint8_t* InputDetailOf(const void* inputDirector);
	// The spawn clock: what ActorMediator slot 19 (S 0xB63B40 / C 0xB5EF20) stamps every Vfx spawn with, read where it
	// reads it (Input::Detail::Director +0x58, the current input frame); -1 without an input director, as slot 19.
	std::int32_t SpawnClock() const;

private:
	static constexpr std::size_t kActors = 0x14, kDirectors = 0x1C;
	const std::uint8_t* Manager(std::size_t at) const;

	template <class F> static void Walk(const std::uint8_t* manager, F& f) {
		if (!manager) return;
		const std::uint8_t* head = Word<const std::uint8_t*>(manager, 36);
		for (const std::uint8_t* node = Word<const std::uint8_t*>(head, 0); node != head; node = Next(node)) {
			if (void* object = Word<void*>(node, 16)) f(object);
		}
	}
	static const std::uint8_t* Next(const std::uint8_t* node);
	template <class T> static T Word(const std::uint8_t* at, std::size_t offset) {
		return *reinterpret_cast<const T*>(at + offset);
	}

	std::uint8_t* system_;
	const BattleAddresses* addresses_;
	const void* image_;
};

} // namespace sfxt::game
