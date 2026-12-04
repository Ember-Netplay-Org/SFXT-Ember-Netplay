#pragma once

// What a fighter of a team looks like in SFxT: a costume and a colour choice, and for a custom colour the ten palette
// ids of the player's save slot (docs/design/EMBER_COSTUMES.md, "The colour model"). The choices are the ones the
// game's own select offers in its colour row, and each one is sent to the battle the way that select sends it:
//
//   colour   shown as     request colour file   customisation block (chara info +0x28)
//   0        Own          1                     ten 0 ids (0 = the cluster's colour in file 1)
//   1        Second       2                     ten 0 ids (the game draws 0 as 1 under file 2: file 2's colours)
//   2..4     Custom 1-3   1                     the save slot's ten ids, 0..63 (2 and above: palette entry id - 2)
//
// Costumes are the game's three: Original, Swap and Alternate (the five console guests have Original alone).
//
// Only the C++ standard library: the room host builds it on Linux with g++ alone. No state.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace sfxte::looks {

// One palette id per colour cluster of a costume (its color_cluster.lua lists at most ten; the block always has ten).
constexpr std::size_t kClusters = 10;
// The highest palette id the game's save accepts (CharaCustomizeData's check): 0 and 1 are the costume's own two
// colour files, 2 to 63 the Customize palette's 62 entries.
constexpr int kMaxPaletteId = 63;
using Palette = std::array<std::uint8_t, kClusters>;

// A fighter's colour choice, as the pick's colour number carries it.
enum class Colour : int { Own = 0, Second = 1, Custom1 = 2, Custom2 = 3, Custom3 = 4 };
constexpr int kColourChoices = 5;
// The edit slots of one costume in the game's save (Custom 1 to 3).
constexpr int kCustomSlots = 3;

constexpr bool ValidColour(int colour)
{
	return colour >= 0 && colour < kColourChoices;
}
// The save slot (0..2) a custom colour names; none for Own and Second.
constexpr std::optional<int> CustomSlotOf(int colour)
{
	if (colour >= static_cast<int>(Colour::Custom1) && colour < kColourChoices) return colour - static_cast<int>(Colour::Custom1);
	return std::nullopt;
}
constexpr int CustomColour(int slot)
{
	return static_cast<int>(Colour::Custom1) + slot;
}
// The game's colour file of a colour choice, counted from 0 as the launch counts it: 1 for Second, 0 otherwise.
constexpr int ColourFileOf(int colour)
{
	return colour == static_cast<int>(Colour::Second) ? 1 : 0;
}

// Every id is one the save can hold.
bool ValidPalette(const Palette& palette);
// The palette a fighter in this colour may carry: any valid one for a custom colour, ten 0 ids otherwise (Own and
// Second take nothing from the save, so every machine builds the same request for them).
bool PaletteFits(int colour, const Palette& palette);

// The game's costumes of a regular fighter, counted from 0.
enum class Costume : int { Original = 0, Swap = 1, Alternate = 2 };
// The English name of costume `costume` (0..2): "Original", "Swap", "Alternate"; "?" for another number.
const char* CostumeName(int costume);

} // namespace sfxte::looks
