#pragma once

// What a synctest needs to name the part of a save that went wrong (BattleGame::KeepImage, DescribeDifference; docs/design/
// EMBER_ROLLBACK_CORE.md section 4.10). A save's mementos live in the engine's rings, which a replay's saves overwrite in
// place, so a save cannot be read back later. Instead, when GameBattle hashes a save in the Local scope (right after it,
// the synctest's scope) the hash hands every part's own hash to a SaveImage (game::HashPartSink): one object's memento
// entry, named by its class and its place among that class's entries, one gap region, named by its row of the gap list
// and its owner, and the sim stream. The parts are exactly what the hash reads, masks and all, so a render-only byte a
// replay may change is never named. The lab's frame record (lab/FrameRecord) collects both scopes' parts with the same
// SaveImage.
//
// With bytes kept (the lab's hunting mode, KeepBytes before Prepare; a frame record's dump frames) every part also keeps
// the bytes the hash read, which the lab compares and writes out (Parts; lab/StateDump). That costs a copy of every hashed
// byte per save, so it is off unless the lab asks.
//
// Fixed storage per image, reserved at Prepare (Reserve): nothing allocates per frame. Game thread only.

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "game/battle/GameplayHash.hxx"

namespace sfxt::battle {

// Where a gap region lies: its owner's vftable (a VA at the preferred base; 0 for the System's control struct) and its
// offset in the owner, so a region found by class (E4's projectiles, E9's seeds) names whose it is.
struct RegionOwner {
	std::uintptr_t vtable = 0;
	std::uint32_t offset = 0;
};

// One part of a save image: a memento entry, a gap region or the sim stream.
struct ImagePart {
	const char* what;      // a class or gap row name, static
	std::uint32_t ordinal; // its place among the parts of the same name
	std::uint64_t hash;
	std::span<const game::ByteRange> ranges; // the hashed ranges of the part (bytes kept only)
	std::span<const std::uint8_t> bytes;     // their bytes, one range after the other (bytes kept only)
	bool stale = false;                      // a memento entry its ring's last record did not write (hash 0, no bytes)
	std::optional<RegionOwner> owner;        // a gap region's
	std::size_t part = 0;                    // the hash's part it folds into (game::GameplayHash::PartAt's index)
	bool cut = false;                        // the hash read some of it, but its bytes did not fit the image's room
};

// One save as one scope's hash read it, part by part, in the order hashed.
class SaveImage final : public game::HashPartSink {
public:
	static constexpr std::size_t kMaxBytes = std::size_t{6} << 20; // the largest save seen is about 1 MiB

	// `image`: the loaded exe the hash's vftables resolve against (owners are named by their VAs in it). `byteRoom`: the
	// most bytes it keeps of one save; past it a part and the parts after it keep none (ImagePart::cut).
	SaveImage(const game::GameplayHash& hash, const void* image, std::size_t byteRoom = kMaxBytes)
		: hash_(&hash), image_(image), byteRoom_(byteRoom) {}

	// Fixed room for one save's parts, and for their bytes when `keepBytes`.
	void Reserve(bool keepBytes);
	// A new save is about to be hashed into this image (the last one is forgotten); its bytes are kept when asked and
	// reserved.
	void Begin(bool keepBytes);
	// The sim stream, as one more part.
	void AddStream(std::uint32_t stream);

	bool Recorded() const { return recorded_; }
	// The bytes this save kept.
	std::size_t BytesKept() const { return bytes_.size(); }
	// The room it holds for bytes (Reserve takes it, Release gives it back).
	std::size_t BytesHeld() const { return bytes_.capacity(); }
	// Gives back all its room (Reserve takes it again).
	void Release();
	std::size_t Count() const { return parts_.size(); }
	ImagePart Part(std::size_t i) const;
	std::vector<ImagePart> Parts() const; // diagnostics: allocates

private:
	static constexpr std::size_t kMaxParts = 2048;
	static constexpr std::size_t kMaxRanges = 16384;
	struct Entry {
		const char* what;
		std::uint32_t ordinal;
		std::uint64_t hash;
		bool stale;
		std::optional<RegionOwner> owner;
		std::size_t part;
		bool cut;
		std::uint32_t firstRange = 0, rangeCount = 0; // into ranges_
		std::uint32_t firstByte = 0;                  // into bytes_
	};

	void Memento(std::size_t ringClass, std::uint64_t hash, std::span<const std::uint8_t> bytes,
	             std::span<const game::ByteRange> hashed) override;
	void Region(const game::ExtraRegion& region, std::uint64_t hash, std::span<const std::uint8_t> bytes,
	            std::span<const game::ByteRange> hashed) override;
	// A vectors part's bytes are its digests ({offset, bytes, hash} per vector, so a byte diff names the vector that
	// differs), then with bytes kept every vector's elements in turn, of which it keeps what the hash read.
	void Contents(std::size_t ringClass, std::uint64_t hash, std::span<const game::VectorDigest> vectors,
	              std::span<const std::span<const std::uint8_t>> elements, std::span<const game::ElementParts> read) override;
	void Add(const char* what, std::size_t part, std::uint64_t hash, bool stale, std::optional<RegionOwner> owner,
	         std::span<const std::uint8_t> bytes, std::span<const game::ByteRange> hashed);

	const game::GameplayHash* hash_;
	const void* image_;
	std::size_t byteRoom_;
	bool reservedBytes_ = false, keepBytes_ = false;
	bool recorded_ = false;
	bool bytesCut_ = false; // a part's bytes did not fit: it and the parts after it keep none
	std::vector<Entry> parts_;              // reserved to kMaxParts
	std::vector<game::ByteRange> ranges_;   // bytes kept: reserved to kMaxRanges
	std::vector<std::uint8_t> bytes_;       // bytes kept: reserved to byteRoom_
	std::vector<std::uint8_t> contents_;    // one vectors part being assembled (grows to the largest, then stays)
	std::vector<game::ByteRange> contentsRead_; // the ranges of it the hash read (the same)
};

// The synctest's images: one per save slot, and the ones the SyncTester keeps by tag.
class BattleImages {
public:
	BattleImages(const game::GameplayHash& hash, const void* image) : hash_(&hash), image_(image) {}

	// The lab's hunting mode: every part keeps the bytes it hashed. Takes effect at the next Prepare.
	void KeepBytes(bool keep) { keepBytes_ = keep; }
	void Prepare(int slots);
	// The sink for slot `slot`'s save, about to be hashed (its earlier parts are forgotten), and its sim stream.
	game::HashPartSink& Record(int slot, std::uint32_t stream);
	void Keep(int slot, int tag);
	// The parts whose hashes differ between two kept images (at most a few named, then a count), or empty.
	std::string Describe(int tagA, int tagB) const;
	// The parts of a kept image, in the order hashed (empty without one).
	std::vector<ImagePart> Parts(int tag) const;

private:
	const SaveImage* Kept(int tag) const;

	const game::GameplayHash* hash_;
	const void* image_;
	bool keepBytes_ = false;
	std::vector<SaveImage> slots_;
	std::map<int, SaveImage> kept_; // diagnostics only: a kept image allocates
};

} // namespace sfxt::battle
