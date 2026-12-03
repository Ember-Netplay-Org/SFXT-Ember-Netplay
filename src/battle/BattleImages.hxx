#pragma once

// What a synctest needs to name the part of a save that went wrong (BattleGame::KeepImage, DescribeDifference; docs/design/
// EMBER_ROLLBACK_CORE.md section 4.10). A save's mementos live in the engine's rings, which a replay's saves overwrite in
// place, so a save cannot be read back later: each part of it is digested when it is hashed in the Local scope (right
// after the save, the synctest's scope) and the digests are kept per slot. A part is one object's memento entry (named
// by its class and its place among that class's objects in map order), one gap region (by its kind and owner), or the
// sim stream; each is digested over the bytes the Local hash reads (HashMasks), so a render-only byte that a replay is
// allowed to change is never named. Fixed storage per slot, reserved at Prepare: nothing allocates per frame. Game thread.

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "game/BattleAddresses.hxx"
#include "game/battle/BattleExtras.hxx"
#include "game/battle/HashMasks.hxx"
#include "game/battle/MementoStore.hxx"

namespace sfxt::battle {

class BattleImages {
public:
	explicit BattleImages(const game::BattleAddresses& addresses);

	void Prepare(int slots);
	// Slot `slot`'s save, right after it was recorded under `key`: every part's digest.
	void Record(int slot, const game::BattleSystem& s, game::FrameKey key, const game::ExtrasImage& extras, std::uint32_t stream);
	void Keep(int slot, int tag);
	// The parts whose digests differ between two kept images (at most a few named, then a count), or empty.
	std::string Describe(int tagA, int tagB) const;

private:
	static constexpr std::size_t kMaxParts = 2048;
	struct Part {
		const char* what;      // a class or region name, static
		std::uint32_t ordinal; // its place among the parts of the same name
		std::uint64_t digest;
	};
	struct Image {
		std::vector<Part> parts; // reserved to kMaxParts
		bool recorded = false;
	};

	void Add(Image& image, const char* what, std::uint64_t digest);
	const char* ClassName(std::size_t ringClass) const;
	std::uint64_t Digest(std::span<const game::MaskGroup> groups, std::span<const std::uint8_t> bytes, std::uint32_t from) const;

	const game::BattleAddresses* addresses_;
	std::array<game::ClassMask, game::kMaskedClasses> masks_;
	std::vector<Image> slots_;
	std::map<int, Image> kept_; // diagnostics only: a kept image allocates
};

} // namespace sfxt::battle
