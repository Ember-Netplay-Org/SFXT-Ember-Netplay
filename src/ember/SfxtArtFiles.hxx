#pragma once

// Where the game keeps a file: its folder has two layers of data, resource\ (the game's own) and patch\ (the
// community pack's files, which the game reads in place of resource\'s of the same name; the console guests' data
// and the Complete PC Fix's corrections live there). The picker reads the game's own pictures at run time from the
// player's installation and never ships them, so it asks here which copy the game would read.
//
// Paths are given relative to a layer with forward slashes ("CMN/ui/common/chara_face/chara_face.emz"). A path that
// would leave the layer (empty, absolute, "..", or a character outside [A-Za-z0-9_.-/]) is refused. No exceptions
// leave this module: the file system is asked through its error_code calls.

#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

namespace sfxte::art {

enum class Layer { Patch, Resource };
// "patch" or "resource".
const char* LayerFolder(Layer layer);

struct GameFile {
	std::filesystem::path path;
	Layer layer = Layer::Resource;
};

// The regular file at `relative` in the patch layer, else in the resource layer; nullopt when neither has it.
std::optional<GameFile> Locate(const std::filesystem::path& gameRoot, std::string_view relative);

// Every regular file directly in the folder `relative`, one per name (the patch layer's copy where both have it),
// sorted by name. A name with a character outside ASCII is skipped: no game file has one, so every file returned has a
// name that converts to a narrow string as it is.
std::vector<GameFile> FilesIn(const std::filesystem::path& gameRoot, std::string_view relative);

} // namespace sfxte::art
