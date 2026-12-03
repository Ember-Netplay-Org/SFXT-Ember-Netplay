#pragma once

// What a synctest needs to name the part of a save that went wrong (BattleGame::KeepImage, DescribeDifference; docs/design/
// EMBER_ROLLBACK_CORE.md section 4.10). A save's mementos live in the engine's rings, which a replay's saves overwrite in
// place, so a save cannot be read back later. Instead, when GameBattle hashes a save in the Local scope (right after it,
// the synctest's scope) the hash hands every part's own hash here (game::HashPartSink): one object's memento entry,
// named by its class and its place among that class's entries, one gap region, named by its row of the gap list, and
// the sim stream. The parts are exactly what the Local hash reads, masks and all, so a render-only byte a replay may
// change is never named. Fixed storage per slot, reserved at Prepare: nothing allocates per frame. Game thread only.

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "game/battle/GameplayHash.hxx"

namespace sfxt::battle {

class BattleImages final : private game::HashPartSink {
public:
	explicit BattleImages(const game::GameplayHash& hash) : hash_(&hash) {}

	void Prepare(int slots);
	// The sink for slot `slot`'s save, about to be hashed (its earlier parts are forgotten), and its sim stream.
	game::HashPartSink& Record(int slot, std::uint32_t stream);
	void Keep(int slot, int tag);
	// The parts whose hashes differ between two kept images (at most a few named, then a count), or empty.
	std::string Describe(int tagA, int tagB) const;

private:
	static constexpr std::size_t kMaxParts = 2048;
	struct Part {
		const char* what;      // a class or gap row name, static
		std::uint32_t ordinal; // its place among the parts of the same name
		std::uint64_t hash;
	};
	struct Image {
		std::vector<Part> parts; // reserved to kMaxParts
		bool recorded = false;
	};

	void Memento(std::size_t ringClass, std::uint64_t hash) override;
	void Region(const game::ExtraRegion& region, std::uint64_t hash) override;
	void Add(const char* what, std::uint64_t hash);

	const game::GameplayHash* hash_;
	std::vector<Image> slots_;
	Image* recording_ = nullptr;
	std::map<int, Image> kept_; // diagnostics only: a kept image allocates
};

} // namespace sfxt::battle
