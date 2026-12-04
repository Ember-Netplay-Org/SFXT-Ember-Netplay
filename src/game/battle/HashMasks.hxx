#pragma once

// The bytes the gameplay hash leaves out (docs/design/EMBER_ROLLBACK_CORE.md section 4.9; requirements R26, R27, R66).
// A static table keyed by vftable (no RTTI name search per object, no learning at run time), one row per recording class
// (MementoStore.hxx: the RING rows and the input director's ring), plus one row per gap region kind that needs one.
// Offsets are in the memento as the ring holds it (its own vftable word at +0), or in the gap region's saved bytes.
//
// Two scopes. Local is everything a restore writes and a replay in one process must reproduce exactly: the synctest's.
// Peers is Local minus what two healthy machines hold differently: the checkpoints'. Each mask group says which:
//   Both       bytes no single process replays either: render products (pose, camera), pointers into the memento's own
//              buffer (an entry's own address), live words no restore writes
//   PeersOnly  bytes one process replays but two never share: heap and image pointers, per-machine state
// So the two scopes differ exactly by the PeersOnly groups (hash_masks_test checks it).
//
// The data is FRaccie's GameplayStates (src/sfxt/System.cxx; MIT, see LICENSE), moved from his "memento offset - 4"
// numbering to memento offsets, with his twice-record (which hid every pointer into the memento's own buffer) replaced
// by the Both groups that lab/CoverageAudit's discovery run lists. Includes: the standard library and game/ only.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "game/BattleAddresses.hxx"
#include "game/battle/BattleExtras.hxx"

namespace sfxt::game {

enum class HashScope : std::uint8_t { Local, Peers };

enum class MaskScope : std::uint8_t { Both, PeersOnly };
// When a group applies to an entry: always, or only while the object's live facing byte says it faces the camera
// (ProjectileFacing.hxx: its matrix rows are then the camera's render product).
enum class MaskWhen : std::uint8_t { Always, FacesCamera };

struct ByteRange {
	std::uint32_t begin, end; // [begin, end); an end past the entry stops at its end
};
constexpr ByteRange kWholeEntry{0, 0xFFFFFFFFu};
// Every memento starts with its own vftable: an image pointer, the same for every entry of a class. Never hashed.
constexpr ByteRange kMementoVtable{0, 4};

struct MaskGroup {
	MaskScope scope;
	MaskWhen when;
	std::span<const ByteRange> ranges;
	const char* reason;
};

// A std::vector inside a memento whose elements the hash reads by value from the buffer the entry owns, in both scopes:
// the offset of its {first, last, end} triple (which an entry-owned mask group hides), and, where some element words
// are not state or not shared between machines, the element size and the groups that mask those words in every
// element, scoped as an entry's groups are (Both: bytes no replay repeats; PeersOnly: heap pointers).
struct HashedVector {
	std::uint32_t offset;
	std::uint32_t elementSize = 0; // 0: every byte is hashed
	std::span<const MaskGroup> elementGroups = {};
};

// A recording class's row. An empty group list hashes the whole memento. `vectors`: the memento's vectors hashed by value,
// in the row's order; `vectorsName` names those contents in reports.
struct ClassMask {
	Vtable vtable;
	const char* name; // its C++ class, for reports
	std::span<const MaskGroup> groups;
	std::span<const HashedVector> vectors = {};
	const char* vectorsName = nullptr;
};

// A gap region kind's row (BattleExtras.hxx); kinds without a row are hashed whole.
struct RegionMask {
	RegionKind kind;
	std::span<const MaskGroup> groups;
};

// One row per recording class of the address table `a` (the vftables are a's; the groups are the same in both exes).
constexpr std::size_t kMaskedClasses = 22;
std::array<ClassMask, kMaskedClasses> ClassMasks(const BattleAddresses& a);
std::span<const RegionMask> RegionMasks();

// The parts of `entry` (a memento: {kMementoVtable.end, size}; a gap region: {0, size}) the hash reads in `scope`: what no
// applicable group covers, in order, as at most kMaxHashedParts ranges written to `parts`; returns how many.
// facesCamera: the FacesCamera groups apply.
constexpr std::size_t kMaxHashedParts = 128;
std::size_t HashedParts(std::span<const MaskGroup> groups, HashScope scope, bool facesCamera, ByteRange entry,
                        std::span<ByteRange, kMaxHashedParts> parts);

} // namespace sfxt::game
