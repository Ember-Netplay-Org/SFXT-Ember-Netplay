#pragma once

// The sidecar as Ember's xlive.dll and launcher meet it: its file names and the one export between it and xlive. Neither
// DLL imports the other (BUILD_PLAN D24): xlive finds the sidecar loaded in its process by name.
//
// The player's name: the sidecar owns it (src/ember/PlayerName.hxx: Ember's profile name) and exports it; xlive signs the
// local user in under it (XUserGetName, XUserGetSigninInfo), so the game's own screens show the name Ember's rooms show.
// xlive asks once, in XLiveInitializeEx (the game's first GFWL call, made after every DLL of the start has loaded), and
// keeps "Player" when no sidecar is loaded.

namespace xlive::sidecar {

// The package's sidecar, and the copy of it the launcher injects (so a build can write the package's while a game runs).
constexpr const wchar_t* kFile = L"SfxtSidecar.dll";
constexpr const wchar_t* kRunCopy = L"SfxtSidecar.run.dll";
// The names a loaded sidecar has: the drop-in start loads kFile, the launcher kRunCopy.
constexpr const wchar_t* kLoadedNames[] = {kFile, kRunCopy};

// The ProductName of Ember's binaries' version resources (xlive.dll, SfxtSidecar.dll): how the launcher and the sidecar
// tell Ember's xlive.dll from the game folder's own (VersionResource.hxx).
constexpr const wchar_t* kProduct = L"SFxT Ember";

constexpr const char* kPlayerNameExport = "SfxtPlayerName";
// Writes the name, UTF-8, NUL-terminated and cut to `size` - 1 bytes, into `name`; returns the bytes written before the
// NUL (0: no name, "Player" stands). `size` 0 writes nothing.
using PlayerNameFn = unsigned(__cdecl*)(char* name, unsigned size);

} // namespace xlive::sidecar
