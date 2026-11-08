#pragma once
// The sidecar's side of the Ember SFxT Patch: reads of the game folder's files that the overlay holds are
// served from the overlay (CreateFileA/W, GetFileAttributes[Ex]A/W, FindFirstFile[Ex]A/W on exact names), so
// the game sees the patch target's data without a byte of its folder changing. Writes, and every path the
// overlay does not list, go to the game's own files untouched.
#include <string>

namespace sfxt::patch {

// Loads overlay\overlay.txt and attaches the hooks (inside the caller's Detours transaction). game: the
// game's folder; overlay: the Ember overlay folder. Returns the number of files served (0: nothing hooked).
size_t AttachRedirect(const std::wstring& game, const std::wstring& overlay);
// Called (from the hooks) for the first served opens: the game's path and the overlay file it got.
void SetRedirectLog(void (*log)(const wchar_t* from, const wchar_t* to));
// The path the game reads for a game-relative file: the overlay's copy when it serves it, else the game's.
std::wstring Effective(const std::string& relative);
// The netplay fingerprint of the game data as the game reads it (overlay applied), from the manifest:
// "patch=<id>-<version>;gameplay=<hash of every gameplay file's bytes>;content=<hash of every content file's
// size>". Two players with the same string run the same gameplay data. Empty when the manifest cannot be read.
std::string DataFingerprint(const std::wstring& manifest);
// For tests: the overlay path that would be served for a full or relative path, or empty.
std::wstring Redirected(const std::wstring& path);
// For tests: sets up the lookup (game folder, overlay, overlay-relative paths) without hooking anything.
void SetRedirect(const std::wstring& game, const std::wstring& overlay, const std::wstring* paths, size_t count);

} // namespace sfxt::patch
