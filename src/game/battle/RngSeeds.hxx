// MIT License. Copyright (c) 2026 FRaccie (see LICENSE). Copied byte for byte from src/sfxt/net/RngSeeds.hxx (commit 653c1889),
// the original left where it is until the sidecar copy is deleted. The text below this notice is his file.
// The objects' EmRandom seeds a rollback saves and puts back (System::SnapshotRng / RestoreRng). The offsets are found
// once per vtable by scanning the first instance for the EmRandom vtable (bounded by the memento size, which can be
// larger than the object), so on another instance an offset can land on a field that is no seed, or past the object
// in the next heap block. A word is a seed only while the word before it is the EmRandom vtable: it is saved only
// then and written back only if it still is. Restoring by address alone wrote into freed and reused memory: the
// second cause of the SFTK+0x148D25 crash (lab P-CDY9 on fbd9f834, full dump, 2026-11-22: a saved "seed" 0x18C past
// a projectile-sized object was map slot 11 of the announcer's sound queue after its map grew into that block; the
// restore wrote the block's old bytes "1.dl" there and the next push wrote through them).
// Header-only, no Windows or game includes.
#pragma once

#include <cstdint>
#include <utility>
#include <vector>

// The core's copy lives in its own inline namespace: the sidecar's original (src/sfxt/net) has the same names in the same
// binary, and two inline definitions of one name must be identical (a copy that diverged was merged with the original
// by the linker: heap corruption in every lab run, 2026-12-04). Users still write net::.
namespace sfxt::net {
inline namespace core {

using SavedSeed = std::pair<std::uint32_t*, std::uint32_t>;

// The word at `seed` is an EmRandom's seed (EmRandom: the vtable, then the 32-bit seed).
inline bool IsSeed(const std::uint32_t* seed, std::uint32_t emRandomVftable) {
	return seed[-1] == emRandomVftable;
}

// Writes each saved seed back where an EmRandom still holds it; returns how many were left alone.
inline std::size_t RestoreSeeds(const std::vector<SavedSeed>& saved, std::uint32_t emRandomVftable) {
	std::size_t skipped = 0;
	for (const auto& [seed, value] : saved) {
		if (IsSeed(seed, emRandomVftable)) *seed = value;
		else ++skipped;
	}
	return skipped;
}

} // namespace core
} // namespace sfxt::net
