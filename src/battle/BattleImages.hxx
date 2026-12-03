#pragma once

// What a synctest needs to name the part of a save that went wrong (BattleGame::KeepImage, DescribeDifference; docs/design/
// EMBER_ROLLBACK_CORE.md section 4.10). A save's mementos live in the engine's rings, which a replay's saves overwrite in
// place, so a save cannot be read back later. Instead, when GameBattle hashes a save in the Local scope (right after it,
// the synctest's scope) the hash hands every part's own hash here (game::HashPartSink): one object's memento entry,
// named by its class and its place among that class's entries, one gap region, named by its row of the gap list, and
// the sim stream. The parts are exactly what the Local hash reads, masks and all, so a render-only byte a replay may
// change is never named.
//
// With bytes kept (the lab's hunting mode, KeepBytes before Prepare) every part also keeps the bytes the hash read, which
// the lab compares and writes out (Parts; lab/StateDump). That costs a copy of every hashed byte per save, so it is off
// unless the lab asks.
//
// Fixed storage per slot, reserved at Prepare: nothing allocates per frame. Game thread only.

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "game/battle/GameplayHash.hxx"

namespace sfxt::battle {

// One part of a kept image: a memento entry, a gap region or the sim stream.
struct ImagePart {
	const char* what;      // a class or gap row name, static
	std::uint32_t ordinal; // its place among the parts of the same name
	std::uint64_t hash;
	std::span<const game::ByteRange> ranges; // the hashed ranges of the part (bytes kept only)
	std::span<const std::uint8_t> bytes;     // their bytes, one range after the other (bytes kept only)
};

class BattleImages final : private game::HashPartSink {
public:
	explicit BattleImages(const game::GameplayHash& hash) : hash_(&hash) {}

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
	static constexpr std::size_t kMaxParts = 2048;
	static constexpr std::size_t kMaxRanges = 16384;
	static constexpr std::size_t kMaxBytes = std::size_t{6} << 20; // the largest save seen is about 1 MiB
	struct Part {
		const char* what;
		std::uint32_t ordinal;
		std::uint64_t hash;
		std::uint32_t firstRange = 0, rangeCount = 0; // into Image::ranges
		std::uint32_t firstByte = 0;                  // into Image::bytes
	};
	struct Image {
		std::vector<Part> parts;              // reserved to kMaxParts
		std::vector<game::ByteRange> ranges;  // bytes kept: reserved to kMaxRanges
		std::vector<std::uint8_t> bytes;      // bytes kept: reserved to kMaxBytes
		bool recorded = false;
		bool bytesCut = false;                // a part's bytes did not fit: it and the parts after it keep none
	};

	void Memento(std::size_t ringClass, std::uint64_t hash, std::span<const std::uint8_t> bytes,
	             std::span<const game::ByteRange> hashed) override;
	void Region(const game::ExtraRegion& region, std::uint64_t hash, std::span<const std::uint8_t> bytes,
	            std::span<const game::ByteRange> hashed) override;
	// A vectors part's bytes are its digests ({offset, bytes, hash} per vector, so a byte diff names the vector that
	// differs), then with bytes kept every vector's elements in turn.
	void Contents(std::size_t ringClass, std::uint64_t hash, std::span<const game::VectorDigest> vectors,
	              std::span<const std::span<const std::uint8_t>> elements) override;
	void Add(const char* what, std::uint64_t hash, std::span<const std::uint8_t> bytes, std::span<const game::ByteRange> hashed);
	const Image* Kept(int tag) const;
	ImagePart View(const Image& image, const Part& part) const;
	// Pairs every part of `a` with `b`'s part of the same name and ordinal (null: none), and b's unmatched parts with null.
	template <class F> static void Pair(const Image& a, const Image& b, F&& f);

	const game::GameplayHash* hash_;
	bool keepBytes_ = false;
	std::vector<Image> slots_;
	Image* recording_ = nullptr;
	std::map<int, Image> kept_; // diagnostics only: a kept image allocates
	std::vector<std::uint8_t> contents_; // one vectors part being assembled (grows to the largest, then stays)
};

} // namespace sfxt::battle
