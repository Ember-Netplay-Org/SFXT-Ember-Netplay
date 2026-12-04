#pragma once

// The costume pictures' names (docs/design/EMBER_COSTUMES.md): one full-body picture per fighter and costume, in the
// costume's own colours, and the stamp of what the pictures' folder was taken from (SfxtLookCache). Nothing takes them
// automatically any more: the game is moved into Customize only by the player's own visit (SfxtCostumes).
//
// No game code, no library.

#include <optional>
#include <string>
#include <string_view>

namespace sfxte::costumes {

// One picture: a fighter (three letters) in a costume (0..2), its own colours.
struct LookKey {
	std::string fighter;
	int costume = 0;
	bool operator==(const LookKey&) const = default;
};
// Its file in the cache folder: "RYU-1.png" for costume 0.
std::string FileName(const LookKey& key);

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
