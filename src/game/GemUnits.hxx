#pragma once

// The player's gem units as the game holds them once its save is loaded (docs/design/EMBER_GEMS.md, "The save"): the
// save data manager's gem customize data (+0x48, a shared_ptr), whose vector at +0x34 holds one record per fighter in
// the game's own fighter order (shared_ptrs, 8 bytes each), each record the fighter's five units of 64 bytes: five slots
// of {int32 state, int32 gem id} (-1: empty), then the unit's name (UTF-16, at most 11 characters). The game's Versus
// select reads a unit the same way (S 0x94F050, C 0x94A790); the fighter's place in the vector is the game's answer to
// its code (S 0x94ABB0, C 0x9462F0). Ember reads the game's loaded structure, never the save file, as it reads the
// custom colours (CustomizeData.hxx). The player copies them into Ember's own sets when they ask (SfxtSaveGems).
// Game thread. Includes: the C++ library alone, and the launch's Gems.

#include "BattleAddresses.hxx"
#include "MemoryReader.hxx"
#include "RequestFill.hxx"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace sfxt::game {

constexpr int kSavedGemUnits = 5;

namespace gemunits {
constexpr std::size_t kManagerGemData = 0x48;          // in the save data manager: the gem customize data's pointer
constexpr std::size_t kRecordsBegin = 0x34, kRecordsEnd = 0x38; // in the gem customize data: the per-fighter vector
constexpr std::size_t kRecordEntry = 8;                // a shared_ptr: the record's pointer, then its counter
constexpr std::size_t kUnitBytes = 64, kSlotBytes = 8, kSlotGem = 4, kUnitName = 40;
constexpr std::size_t kNameChars = 11;
constexpr std::size_t kRecordBytes = kSavedGemUnits * kUnitBytes; // 320
} // namespace gemunits

// One unit as the player saved it: its gems in slot order (0xFFFF: empty) and its name.
struct SavedGemUnit {
	Gems gems = kNoGems;
	std::u16string name;
};
using SavedGemUnits = std::array<SavedGemUnit, kSavedGemUnits>;

enum class GemReadError {
	Unreadable, // the data or the record could not be read
	NoFighter,  // the save has no record at the fighter's place
	BadValue,   // a gem id outside 0..0xFFFE that is not -1: not one the game wrote
};
const char* Describe(GemReadError error);

struct GemUnitsRead {
	std::optional<SavedGemUnits> units;
	GemReadError error = GemReadError::Unreadable; // when units is empty
};

// The record at place `fighter` of the gem customize data at `data`.
GemUnitsRead ReadGemUnits(const MemoryReader& memory, std::uintptr_t data, int fighter);

// The save manager's and the fighter place's addresses for the exe at `image`; false when the place's function is not
// the one the table names (no saved units are read then). Once.
bool InstallGemUnits(const BattleAddresses& addresses, const void* image = MainImage());
// The live units of fighter `code` (ReadGemUnits on this process, at the game's place for the code).
GemUnitsRead SavedGemUnitsOf(std::string_view code);

} // namespace sfxt::game
