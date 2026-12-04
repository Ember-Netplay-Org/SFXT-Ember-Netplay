#pragma once

// The player's name as Ember's sidecar hands it to Ember's xlive.dll: the contract of the one export between them. The
// sidecar owns the name (src/ember/PlayerName.hxx: Ember's profile name); xlive signs the local user in under it
// (XUserGetName, XUserGetSigninInfo), so the game's own screens show the name Ember's rooms show. Neither DLL imports the
// other (BUILD_PLAN D24): xlive looks the export up by name in the loaded sidecar, once, in XLiveInitializeEx (the game's
// first GFWL call, made after every DLL of the start has loaded), and keeps "Player" when no sidecar is loaded.

namespace xlive {

constexpr const wchar_t* kSidecarModule = L"SfxtSidecar.dll";
constexpr const char* kPlayerNameExport = "SfxtPlayerName";

// Writes the name, UTF-8, NUL-terminated and cut to `size` - 1 bytes, into `name`; returns the bytes written before the
// NUL (0: no name, "Player" stands). `size` 0 writes nothing.
using SidecarPlayerNameFn = unsigned(__cdecl*)(char* name, unsigned size);

} // namespace xlive
