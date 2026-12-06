#pragma once

// The player's per-character voice as the game's options hold it (docs/design/EMBER_VERSUS_RE.md Q7; Voice.hxx): the
// loaded save's option data (the save data manager's +0x68 shared_ptr), whose OptionPart::SoundSettings at +0xDC keeps
// one int per chara in its vector at +0xF4/+0xF8, in the game's const.lua `charas` order (SfxtRosterData.inc). 0 is the
// character's own default voice, 1 Japanese, 2 English: the game's own select copies the entry into chara info +0x18
// (S 0x9A8D00, the index it uses being the chara's place, S 0x408A40 +0x30, which counts in that same order). Ember
// reads the game's loaded structure, never the save file, as it reads the custom colours (CustomizeData.hxx).
// Game thread. Includes: the C++ library alone.

#include "BattleAddresses.hxx"
#include "MemoryReader.hxx"
#include "Voice.hxx"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace sfxt::game {

namespace voiceoptions {
constexpr std::size_t kManagerOptions = 0x68;                  // in the save data manager: the option data's shared_ptr
constexpr std::size_t kVoicesBegin = 0xF4, kVoicesEnd = 0xF8; // in the option data: SoundSettings' per-chara vector
} // namespace voiceoptions

// The voice the options hold for chara `fighter` (its const.lua `charas` index, which is a roster id: roster::FighterAt
// (id)); none when the option data or its vector cannot be read, the place is past the vector, or the value is not 0, 1
// or 2.
std::optional<Voice> ReadVoice(const MemoryReader& memory, std::uintptr_t optionData, int fighter);

// The save manager's address for the exe at `image`. Once.
void InstallVoiceOptions(const BattleAddresses& addresses, const void* image = MainImage());
// The live voice of chara `fighter` in this process (ReadVoice on the loaded option data); none before the save's
// options are loaded.
std::optional<Voice> SavedVoice(int fighter);

} // namespace sfxt::game
