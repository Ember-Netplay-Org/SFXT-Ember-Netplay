#pragma once

// The player's custom colours as Ember uses them (docs/design/EMBER_COSTUMES.md): read from the game's loaded save
// (game/CustomizeData), kept per fighter until the editor saves again (the reads run every frame a chip row shows, and
// the runtime asks for the payload every frame a Rematch waits). Game thread.
//   - the seat's payload for the pick the runtime sends: each custom colour's ten ids and each fighter's voice
//     (game/VoiceOptions);
//   - a custom slot's ten chips for its owner's picker.

#include "ember/SfxtLook.hxx"
#include "game/CustomizeData.hxx"

#include "common/SeatPayload.hxx"
#include "common/SelectionPick.hxx"

#include <array>
#include <cstdint>
#include <optional>

namespace sfxte::costumes {

// The save's record of `code` (three letters), read again once the editor has saved.
const sfxt::game::SaveRead& SavedRecord(const char* code);

// The seat's payload for the pick the runtime sends (GameState::SeatPayloadFor): each custom colour's ten ids from the
// save as it holds them now, a fighter whose record cannot be read going in its own colours (logged); the gem units
// the pick's choices give (SfxtSaveGems UnitsOf); and each fighter's voice from the save's sound options
// (game/VoiceOptions, the character's own voice when the save has none).
sf4e::selection::SeatPayload PayloadFor(const sf4e::selection::Pick& pick);

// An 8-bit colour of the Customize palette, or a cluster in the costume's own colours (ids 0 and 1: files 1 and 2).
struct Chip {
	std::uint8_t r = 0, g = 0, b = 0;
	enum class Kind { Palette, OwnFirst, OwnSecond } kind = Kind::Palette;
};
// The chips of custom slot `slot` of `fighter` (a roster id) in `costume`: one per colour cluster; none when the save or
// the palette cannot be read.
std::optional<std::array<Chip, looks::kClusters>> SlotChips(int fighter, int costume, int slot);

} // namespace sfxte::costumes
