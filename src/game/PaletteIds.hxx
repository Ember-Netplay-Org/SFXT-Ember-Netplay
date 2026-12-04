#pragma once

// A costume's customisation block as the game holds it everywhere (docs/design/EMBER_COSTUMES.md, "The colour model"):
// one palette id per colour cluster of the costume, ten of them, as the battle request's chara info carries them at
// +0x28, the Customize editor edits them and the save keeps them (CharaCustomizeData, 3 costumes x 3 slots of them).
// Id 0 draws a cluster in colour file 1's colour, id 1 in file 2's, an id N of 2 and above in the Customize palette's
// entry N - 2. The one definition the request, the save reader, the look model and the seat's payload share.
//
// Only the C++ standard library: the room host builds the look model on Linux with g++ alone.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace sfxt::game {

constexpr std::size_t kPaletteClusters = 10;
// The highest id the save accepts (CharaCustomizeData's check): 0 and 1 the costume's two colour files, 2 to 63 the
// palette's 62 entries.
constexpr int kMaxPaletteId = 63;
using Palette = std::array<std::uint8_t, kPaletteClusters>;

inline bool ValidPalette(const Palette& palette)
{
	return std::all_of(palette.begin(), palette.end(), [](std::uint8_t id) { return id <= kMaxPaletteId; });
}

// The Customize palette's entry an id draws: ids 2..63 are entries id - 2; 0 and 1 (the costume's own colour files)
// are none.
constexpr std::optional<std::size_t> PaletteEntryOf(int id)
{
	if (id < 2 || id > kMaxPaletteId) return std::nullopt;
	return static_cast<std::size_t>(id - 2);
}

} // namespace sfxt::game
