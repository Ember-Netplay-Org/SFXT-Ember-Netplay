#pragma once

// A checkpoint's part sums: beside the one hash two machines compare (CheckpointLog.hxx), the sum of each part the game's
// hash folds into it, in the game's own fixed part order (SFxT: game/battle/GameplayHash.hxx, HashPart). They go out with
// the hash (the room's BattleHashV2 "parts"), so when two machines' hashes of a checkpoint differ, either one names the
// parts that differ (ember/SfxtVerification and its desync report). Diagnostics only: the hash alone says whether two
// checkpoints are equal.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace sfxt::netplay {

struct PartSums {
	// Room for every part a game names (SFxT: at most 38); the room's message carries at most 64.
	static constexpr std::size_t kMax = 48;
	std::array<std::uint32_t, kMax> sums{};
	std::size_t count = 0;
	std::span<const std::uint32_t> All() const { return {sums.data(), count}; }
};

// One checkpoint's hash in the peers' scope and its part sums, as the game hands them over (BattleGame::HashCheckpoint).
struct CheckpointHash {
	std::uint64_t value = 0;
	PartSums parts;
};

// How this machine's part sums of a checkpoint compare with another machine's.
struct PartsCompared {
	enum class Outcome : std::uint8_t {
		Compared,   // `differing` lists the parts whose sums differ, in part order (empty: only the hash differs)
		NoneHere,   // this machine has none for the checkpoint: no longer kept, or its game names no parts
		NoneThere,  // the other machine sent none
		OtherLists, // the two lists differ in length, so they are not the same part list
	};
	Outcome outcome = Outcome::Compared;
	std::vector<std::size_t> differing;
};

inline PartsCompared CompareParts(const PartSums* here, std::span<const std::uint32_t> there) {
	using Outcome = PartsCompared::Outcome;
	if (!here || here->count == 0) return {Outcome::NoneHere, {}};
	if (there.empty()) return {Outcome::NoneThere, {}};
	if (there.size() != here->count) return {Outcome::OtherLists, {}};
	PartsCompared compared;
	for (std::size_t part = 0; part < here->count; ++part) {
		if (here->sums[part] != there[part]) compared.differing.push_back(part);
	}
	return compared;
}

} // namespace sfxt::netplay
