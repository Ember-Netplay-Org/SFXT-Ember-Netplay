#pragma once
// The sidecar's side of the Ember SFxT Patch: reads of the game folder's files that the overlay holds are
// served from the overlay (CreateFileA/W, GetFileAttributes[Ex]A/W, FindFirstFileA/W and FindFirstFileExW on
// exact names), so the game sees the patch target's data without a byte of its folder changing. Writes, and every
// path the overlay does not list, go to the game's own files untouched.
#include <string>

namespace sfxt::game {
class HookSet;
}

namespace sfxt::patch {

// Loads overlay\overlay.txt and adds the file hooks to `hooks`, which the caller commits. game: the game's folder;
// overlay: the Ember overlay folder. Returns the number of files served (0: nothing hooked).
size_t AttachRedirect(game::HookSet& hooks, const std::wstring& game, const std::wstring& overlay);
// Empties the table after a failed commit, so nothing claims files are served that the game cannot see.
void ClearRedirect();
// Called (from the hooks) for the first served opens: the game's path and the overlay file it got.
void SetRedirectLog(void (*log)(const wchar_t* from, const wchar_t* to));
// The folder of the process's exe (the game's folder in the game; empty when the path does not fit).
std::wstring GameFolder();
// The netplay fingerprint of the game data as the game reads it, from the manifest: each file is read at its
// path in game, through the hooked file API, so it is the overlay's copy exactly when the hooks serve it.
// "patch=<id>-<version>;gameplay=<hash of every gameplay file's bytes>;content=<hash of every content file's
// size, and a hashed one's bytes>". Two players with the same string run the same gameplay data. Empty when the manifest cannot be read.
std::string DataFingerprint(const std::wstring& manifest, const std::wstring& game);
// What the room says about game data, from the same manifest: the target's name ("Complete PC Fix v1.2") and, when the
// game reads an outdated release's data (Release, through the hooked file API), how to fix it ("This game is Complete
// PC Fix v1.1: update it to v1.2"; empty otherwise). Both empty when the manifest cannot be read.
struct DataNames {
	std::string target, update;
};
DataNames GameDataNames(const std::wstring& manifest, const std::wstring& game);
// For tests: the overlay path that would be served for a full or relative path, or empty.
std::wstring Redirected(const std::wstring& path);
// For tests: sets up the lookup (game folder, overlay, overlay-relative paths) without hooking anything.
void SetRedirect(const std::wstring& game, const std::wstring& overlay, const std::wstring* paths, size_t count);

} // namespace sfxt::patch
