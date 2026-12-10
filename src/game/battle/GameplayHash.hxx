#pragma once

// The 64-bit hash of one save (docs/design/EMBER_ROLLBACK_CORE.md section 4.9): the memento entries RecordMementos just
// wrote (read through each ring's key, never recorded twice and never through FindById), the gap regions the slot saved
// and the sim RNG stream, in one of the two HashMasks scopes. netplay's BattleGame::HashSlot is this value; battle/ maps
// netplay's scope onto HashScope (game/ includes neither the library nor netplay/).
//
// Independent of where objects are: each entry and region is hashed alone, the hashes of one class (or of the regions)
// are summed, and the class sums are folded in the fixed ring class order (MementoStore.hxx), so neither the map order
// nor the heap addresses of objects reach the value. Nothing allocates per hash. Game thread only.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include "game/battle/BattleExtras.hxx"
#include "game/battle/HashMasks.hxx"
#include "game/battle/MementoStore.hxx"

namespace sfxt::game {

// One save as the hash reads it: the key the mementos were recorded under, the slot's gap regions, the sim stream.
struct SavedState {
	FrameKey key;
	ExtrasImage extras;
	std::uint32_t simStream = 0;
};

// The parts a hash folds into its value, each also summed on its own (HashedSave::Parts): what a checkpoint's part sums
// are indexed by, so a desync report names the parts two machines differ in (netplay/CheckpointParts.hxx). In order:
// every ring class (its entries, their vectors' contents included, and its stale count), every row of the gap list
// (ExtraPart: its regions), the objects of a memento class with no RING row (their count), the sim stream. The value
// folds the same contributions it always did, so splitting them changes nothing it says.
struct HashPart {
	enum class Kind : std::uint8_t { RingClass, Region, Unrecorded, SimStream };
	Kind kind = Kind::RingClass;
	std::size_t index = 0; // the ring class, or the ExtraPart; 0 for the other two
};
constexpr std::size_t kMaxHashParts = kMaxRingClasses + kExtraParts + 2;

// What one hash read, beside its value (each count is folded into the value too).
struct HashedSave {
	std::uint64_t value = 0;
	int entries = 0;  // memento entries hashed
	int stale = 0;    // objects whose ring's last record was not under the key: a save the hash cannot see
	int unknown = 0;  // objects of a memento class with no RING row
	int regions = 0;  // gap regions hashed
	// Each part's own sum (GameplayHash::PartAt says which part an index is): 32 bits of the part's contribution, mixed.
	std::array<std::uint32_t, kMaxHashParts> partSums{};
	std::size_t partCount = 0;
	std::span<const std::uint32_t> Parts() const { return {partSums.data(), partCount}; }
};

// A recording class the hash cannot treat as the table says: listed once, the first time an object of it is hashed.
enum class HashGap : std::uint8_t {
	NoMaskRow, // a ring class with no ClassMask row: hashed whole
	NoRingRow, // a memento class with no RING row: not hashed at all
};
struct ClassGap {
	HashGap gap;
	std::uintptr_t vtable; // the class's vftable VA at the preferred base, as the tables list it
};

// One std::vector inside a memento entry, its elements read by value (both scopes; HashMasks.hxx ClassMask::vectors):
// its offset in the memento, its element bytes and their hash. A triple that is not a plausible vector counts 0 bytes and
// is never read through.
struct VectorDigest {
	std::uint32_t offset = 0, bytes = 0;
	std::uint64_t hash = 0;
};
constexpr std::size_t kMaxHashedVectors = 32;
// What a scope read of each element of one vector: `size` bytes an element and the ranges of one element its element
// groups leave (HashMasks.hxx HashedVector), or size 0 when every byte of the vector is read.
struct ElementParts {
	std::uint32_t size = 0;
	std::array<ByteRange, 4> parts{};
	std::size_t count = 0;
	std::span<const ByteRange> Parts() const { return {parts.data(), count}; }
};

// Each part's own hash as Hash folds it in: what a synctest names when two saves differ (battle/BattleImages). A part is
// one object's memento entry (its ring class; a stale entry reports 0 and no bytes) or one gap region. `bytes` is the
// whole entry or region, `hashed` the ranges of it the scope's masks leave (what the hash read): the lab's byte diffs and
// state dumps (lab/StateDump) keep exactly those. Both spans are valid only during the call.
class HashPartSink {
public:
	virtual void Memento(std::size_t ringClass, std::uint64_t hash, std::span<const std::uint8_t> bytes,
	                     std::span<const ByteRange> hashed) = 0;
	virtual void Region(const ExtraRegion& region, std::uint64_t hash, std::span<const std::uint8_t> bytes,
	                    std::span<const ByteRange> hashed) = 0;
	// Right after the Memento call of an entry whose vectors' contents were hashed: each vector's digest (their fold is
	// already in that entry's hash), its elements and what the hash read of each element, valid only during the call.
	virtual void Contents(std::size_t ringClass, std::uint64_t hash, std::span<const VectorDigest> vectors,
	                      std::span<const std::span<const std::uint8_t>> elements, std::span<const ElementParts> read) = 0;

protected:
	~HashPartSink() = default;
};

class GameplayHash {
public:
	// The masks for `a`'s classes (ClassMasks(a), RegionMasks()), matched to its ring classes once.
	explicit GameplayHash(const BattleAddresses& a);

	// Right after the save: before any other record or restore, every Known ring's last entry is the save's. `parts`, when
	// given, hears every part's hash.
	HashedSave Hash(const BattleSystem& s, const SavedState& save, HashScope scope, HashPartSink* parts = nullptr);

	// A ring class's C++ name from the mask table, or null without a row.
	const char* RingClassName(std::size_t ringClass) const { return maskOf_[ringClass] ? maskOf_[ringClass]->name : nullptr; }
	// Its vectors' contents, the same way.
	const char* RingClassVectorsName(std::size_t ringClass) const {
		return maskOf_[ringClass] ? maskOf_[ringClass]->vectorsName : nullptr;
	}

	// The parts of this battle's hashes (HashPart): how many, which one an index of HashedSave::Parts is, and its name as
	// a desync report gives it ("Chara::Detail::Actor", "E12 camera", "sim stream").
	std::size_t PartCount() const;
	HashPart PartAt(std::size_t part) const;
	std::string PartName(std::size_t part) const;
	// Where each kind of part sits in HashedSave::Parts (HashPart's order): the ring classes first, from 0 (a ring class's
	// part is its index), then the regions' rows, the unrecorded objects and the sim stream.
	std::size_t RegionPart(ExtraPart part) const;
	std::size_t UnrecordedPart() const { return RingClassCount(*addresses_) + kExtraParts; }
	std::size_t SimStreamPart() const { return UnrecordedPart() + 1; }

	// Every class hashed against the table's intent so far, each once, in the order met (the caller logs new ones).
	std::span<const ClassGap> Gaps() const { return {gaps_.data(), gapCount_}; }

private:
	static constexpr std::size_t kMaxGaps = kMaxRingClasses + 64;

	void NoteGap(HashGap gap, std::uintptr_t vtable);

	const BattleAddresses* addresses_;
	std::array<ClassMask, kMaskedClasses> masks_;
	std::array<const ClassMask*, kMaxRingClasses> maskOf_{}; // per ring class; null: no row (hashed whole)
	std::array<ClassGap, kMaxGaps> gaps_{};
	std::size_t gapCount_ = 0;
};

} // namespace sfxt::game
