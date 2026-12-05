#pragma once

// The costume pictures' names (docs/design/EMBER_COSTUMES.md): one full-body picture per fighter and costume in the
// costume's own colours, one per custom slot the player has left the editor on, and the stamp of what the pictures'
// folder was taken from (SfxtLookCache).
//
// No game code, no library (the palette's ids are the standard library's array).

#include "ember/SfxtLook.hxx"
#include "game/PaletteIds.hxx"

#include <optional>
#include <string>
#include <string_view>

namespace sfxte::costumes {

// A custom slot's picture: the slot (0..2) and the ten ids it was taken in. The ids are part of the name, so a picture
// is found only while the save holds the colours it shows (edited outside Ember, the slot shows its chips alone).
struct CustomLook {
	int slot = 0;
	sfxt::game::Palette ids{};
	bool operator==(const CustomLook&) const = default;
};
// One picture: a fighter (three letters) in a costume (0..2), its own colours or a custom slot's.
struct LookKey {
	std::string fighter;
	int costume = 0;
	std::optional<CustomLook> custom;
	bool operator==(const LookKey&) const = default;
};
// Its file in the cache folder: "RYU-1.png" for costume 0's own colours, "RYU-1-c2-<ids>.png" for its custom slot 1
// (the ten ids as two hex digits each).
std::string FileName(const LookKey& key);
// The key of a file stem ("RYU-1", "RYU-1-c2-0a0b..."); none for any other name.
std::optional<LookKey> KeyOfStem(std::string_view stem);
// What every picture of a custom slot's stem starts with, whatever its ids ("RYU-1-c2-"): the slot keeps one. None for
// a costume's own colours.
std::optional<std::string> SlotPrefix(const LookKey& key);

// What the cache folder's pictures were taken from: the game data's fingerprint and the picture format (the box, the
// size, the presentation). One line each in stamp.txt; another stamp empties the folder.
struct CacheStamp {
	std::string gameData;
	int format = 0;
	bool operator==(const CacheStamp&) const = default;
};
std::string WriteStamp(const CacheStamp& stamp);
std::optional<CacheStamp> ReadStamp(std::string_view text);

} // namespace sfxte::costumes
