#pragma once

// lab/CoverageAudit, discovery mode (docs/design/EMBER_ROLLBACK_CORE.md section 8 row B3, open question X6): the words of
// each recording class's memento that differ between two records of the same unchanged object. Those are what the hash
// must mask in both scopes (game/battle/HashMasks.cxx) because no replay reproduces them: chiefly pointers into the
// memento's own buffer (FRaccie's reason to record twice for every hash; GameplayHash never does). Package B5 adds the
// coverage mode (fields an update writes that no memento holds) beside it.
//
// HOW TO RUN IT (owed to the first in-game lab session; the lab driver is a later package): in a lab Versus battle, once
// the round runs (after FIGHT, inputs live), between two frames on the game thread, call DiscoverChangingWords on the
// battle's BattleSystem and log Describe(c) for every class. Do it in three battles that between them put every class on
// the field (Ryu/Ken with fireballs and supers; Cole or Pac-Man for camera-facing projectiles; a guest and an item user,
// e.g. Vega's claw or Cody's knife), once early in a round and once after a hit spark (so Vfx actors and the container
// hold live objects). Each line reads
//     coverage: 0x00E3512C memento 0x2904 x2: own-buffer +0x1BF8..+0x1C10; ring-buffer ...; per-record +0x...
// HOW IT BECOMES MASK ROWS: the VA names the class in MementoTable.inc (MementoTable.Community.inc for the Community exe;
// the offsets are the same in both). Every own-buffer word goes into that class's row in HashMasks.cxx as a Both group
// ("pointers into the memento's own buffer", citing the run), and so does every ring-buffer word (a pointer into the
// ring's storage, which a replayed save writes elsewhere); a per-record word is inspected first (its two values are
// logged: a counter the record bumps, or the heap buffers of a vector the memento owns, is masked Both with its reason;
// anything else is a finding for B5). A class with no line in any of the
// three runs has none. Per-machine words (heap and image pointers two PCs differ in) are not found this way: they come
// from a frame-0 two-copy diff of Peers-scope dumps (R3), as FRaccie's list did.
//
// Includes: game/ only (lab/ may include battle/, game/ and netplay/). Developer builds only.

#include <cstdint>
#include <string>
#include <vector>

#include "game/battle/MementoStore.hxx"

namespace sfxt::lab {

enum class WordChange : std::uint8_t {
	OwnBuffer,  // a pointer into the entry itself, at the same place in both entries: the entry's own address
	RingBuffer, // a pointer into the ring's buffer outside the entry (another entry's storage, or the metadata)
	PerRecord,  // any other word two records of an unchanged object disagree on
};
struct ChangedWord {
	std::uint32_t offset; // in the memento
	WordChange change;
	std::uint32_t first = 0, second = 0; // the two records' values (the first object's that differed)
};
struct ClassDiscovery {
	std::uintptr_t vtable = 0;  // the ring class's vftable VA at the preferred base, as MementoTable*.inc lists it
	std::uint32_t mementoSize = 0;
	int objects = 0;            // instances recorded twice
	std::vector<ChangedWord> words; // over every instance, by offset; PerRecord wins where instances disagree
};
struct Discovery {
	std::vector<ClassDiscovery> classes; // every ring class met, in ring class order
	int unknownRings = 0; // objects of memento classes with no RING row: add the row (BattleAddresses.inc) first
	int unreadable = 0;   // objects whose two records were not both found (a ring that did not record: mode 2)
};

// The scratch ids: no save uses them, so no load ever finds these entries.
constexpr game::MementoId kScratchFirst{0xFFFFFFF0u, 0xFFFFFFF0u};
constexpr game::MementoId kScratchSecond{0xFFFFFFF1u, 0xFFFFFFF1u};

// Records every recording object twice (its slot 6, game code) and compares the two entries word by word. It leaves the
// two scratch entries in every ring, two entries of depth gone until they are overwritten: a lab battle only.
Discovery DiscoverChangingWords(const game::BattleSystem& s);

// The log lines for one class (the format above, with runs of consecutive words as +0xA..+0xB, end exclusive), split so
// that none is longer than `width`; a last line gives the first few per-record words' two values.
std::vector<std::string> Describe(const ClassDiscovery& c, std::size_t width = 400);

} // namespace sfxt::lab
