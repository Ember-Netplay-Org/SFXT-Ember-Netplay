#pragma once

// The player's custom colours as the game holds them once its save is loaded (docs/design/EMBER_COSTUMES.md, "The
// save"): CharaCustomizeData, a std::map from a fighter's three-letter code to 3 costumes x 3 edit slots x 10 palette ids
// (int32 each), reached from the save data manager (+0x28). Ember reads the game's loaded structure, never the save file:
//   - ReadFighterPalettes walks the map in game memory through a GameMemory (the real process, or a test's fake);
//   - the commit detour (the editor's "one fighter's nine edits into the save data", called as the player leaves the
//     editor) counts each commit that changed a block: CommitsSeen() is the change notification. The commit saves only
//     each edit's decided colours, never the previews the editor draws (CustomizeEditor's picture mode changes those);
//   - the Customize palette's 64 RGBA entries (built at boot) as 8-bit colours, for the owner's colour chips.
// Game thread. Includes: the C++ library alone.

#include "BattleAddresses.hxx"
#include "HookSet.hxx"
#include "VersusLaunch.hxx" // LaunchPalette, kMaxPaletteId

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace sfxt::game {

// Reads `size` bytes of the game's memory at `address`; false when they cannot be read.
class GameMemory {
public:
	virtual ~GameMemory() = default;
	virtual bool Read(std::uintptr_t address, void* out, std::size_t size) const = 0;
	template <class T> std::optional<T> Get(std::uintptr_t address) const {
		T value{};
		if (!Read(address, &value, sizeof value)) return std::nullopt;
		return value;
	}
};
// This process's memory (a read that would fault fails instead).
const GameMemory& ProcessMemory();

constexpr int kSaveCostumes = 3, kSaveSlots = 3;
// One fighter's record: [costume][slot], each the ten palette ids of that edit.
using FighterPalettes = std::array<std::array<LaunchPalette, kSaveSlots>, kSaveCostumes>;

// The layout of CharaCustomizeData and its map (MSVC 2010 std::map<std::string, int32[3][3][10]>), as the exe reads it.
namespace customize {
constexpr std::size_t kMapHead = 0x38, kMapSize = 0x3C;                 // in CharaCustomizeData
constexpr std::size_t kNodeLeft = 0x0, kNodeParent = 0x4, kNodeRight = 0x8; // in a tree node
constexpr std::size_t kNodeKey = 0x0C, kNodeValue = 0x28, kNodeIsNil = 0x191;
constexpr std::size_t kStringSso = 16, kStringSize = 0x10, kStringCapacity = 0x14; // in a std::string: text in place below 16
constexpr std::size_t kRecordBytes = kSaveCostumes * kSaveSlots * kPaletteClusters * sizeof(std::int32_t); // 360
constexpr int kMaxDepth = 64; // a red-black tree of the 55 fighters is far shallower
} // namespace customize

enum class SaveReadError {
	Unreadable,   // the data or a node could not be read
	NoFighter,    // the map has no record for that code (a save from before the fighter existed)
	BadValue,     // an id outside 0..kMaxPaletteId: the save's own check would refuse it
};
const char* Describe(SaveReadError error);

struct SaveRead {
	std::optional<FighterPalettes> palettes;
	SaveReadError error = SaveReadError::Unreadable; // when palettes is empty
};

// The record of fighter `code` in the CharaCustomizeData at `data`.
SaveRead ReadFighterPalettes(const GameMemory& memory, std::uintptr_t data, std::string_view code);

// An 8-bit colour of the Customize palette.
struct PaletteColour {
	std::uint8_t r = 0, g = 0, b = 0;
	bool blank = true; // an entry the game left unset (the console colours where ConsoleColours did not fill them)
};
constexpr std::size_t kPaletteEntries = 64;
// The colour palette id `id` draws: ids 2..63 are entries id - 2; 0 and 1 are the costume's own two colour files (no
// entry: none).
std::optional<std::size_t> PaletteEntryOf(int id);
// The entries from the game's RGBA floats (float[64][4], 0..1).
std::array<PaletteColour, kPaletteEntries> PaletteFromFloats(const float (&rgba)[kPaletteEntries][4]);

// The commit detour into `hooks`, and the save manager's and palette's addresses, for the exe at `image`. Once.
void InstallCustomizeData(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());
// The CharaCustomizeData of the loaded save; 0 before the save manager has one.
std::uintptr_t CustomizeDataAddress();
// The live record of `code` (ReadFighterPalettes on this process).
SaveRead SavedPalettes(std::string_view code);
// How many commits changed a block since the process started (the editor saved an edit).
std::uint32_t CommitsSeen();
// The code of the fighter whose edits the last changing commit saved.
std::string LastCommittedFighter();
// The Customize mode's first-visit help (four pages and a notice) counts as seen, in memory only: the save keeps the
// flag only if the game writes the save for another reason. For the automatic pass, which has no one to read it.
void MarkHelpSeen();
// The game's palette once it is built (boot), else none.
std::optional<std::array<PaletteColour, kPaletteEntries>> GamePalette();

} // namespace sfxt::game
