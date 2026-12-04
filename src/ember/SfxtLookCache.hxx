#pragma once

// The costume pictures on disk (docs/design/EMBER_COSTUMES.md, "The pass"): `<settings>\looks\<CODE>-<costume>.png`,
// one per fighter per costume in its own colours, under a stamp of the game data and the picture format
// (SfxtCostumePass.hxx CacheStamp): another stamp empties the folder. Bounded (kFolderLimit). Game thread.

#include "ember/SfxtCostumePass.hxx"
#include "preview/PreviewImage.hxx"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace sfxte::costumes {

// The pictures' format: the box, the stored size and the editor's presentation. A change takes them all again.
constexpr int kPictureFormat = 1;
// The folder holds at most this much; nothing more is written past it (155 pictures take about 20 MB).
constexpr std::uintmax_t kFolderLimit = 64ull << 20;

// The stamp of this game's data and the picture format; none until the game data's fingerprint has been read.
std::optional<CacheStamp> GameStamp();
// Opens the folder for `stamp` (emptied and stamped again when it holds another's) and notes the pictures in it.
void OpenLooks(const CacheStamp& stamp);
bool HasPicture(const LookKey& key);
// The picture of `fighter` (a roster id) in `costume`, once it is in the folder.
std::optional<std::filesystem::path> PictureFile(int fighter, int costume);
// Writes `picture` as `key`'s file; false with the reason in *why.
bool WritePicture(const LookKey& key, const sfxt::preview::Bgra& picture, std::string* why);
// How many pictures the folder holds.
std::size_t PictureCount();

} // namespace sfxte::costumes
