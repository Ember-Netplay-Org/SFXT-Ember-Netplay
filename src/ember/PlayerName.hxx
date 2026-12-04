#pragma once

// The one name this copy's player plays under, in Ember's rooms (the runtime's display name, EmberHost) and in the game's
// own screens (the main menu's Battle Profile, through Ember's xlive.dll: XUserGetName and XUserGetSigninInfo). It is the
// profile's saved displayName in Ember's settings (the library's SettingsStore beside the sidecar), or in a lab build a
// test copy's own (SidecarLayer::testName: SFXT_NAME, the two-copy rig's player1 and player2), which is never saved.
// A player with no saved name gets a fresh one at the first start, "Player-" and four random digits, saved as their
// displayName so it never changes on its own (SFxT has no platform name, as SF4 and SFV Ember take Steam's, and two
// players both called "Player" could not share a room). Nothing of the machine's is in it; the player renames in Settings.
//
// Read once per process, at the first ask: xlive asks in XLiveInitializeEx, the game's first GFWL call, before the
// runtime starts. A name changed in Ember's settings reaches the game's screens at the next start.
//
// xlive.dll has no import on the sidecar (BUILD_PLAN D24): it finds the name through the sidecar's export that
// xlive/include/EmberSidecar.hxx names (src/sfxt/Sidecar.cxx, over CopyPlayerName).

#include <cstdint>
#include <functional>
#include <string>

#include <nlohmann/json.hpp>

namespace sf4e::netplay {
class SettingsStore;
}

namespace sfxte {

// A test copy's name (a lab build's), before the first ask (DllMain: EmberHost::InstallEmber). Empty: none.
void UseTestName(std::string name);

// The name for this copy (see above). Any thread; the first call reads the settings.
const std::string& PlayerName();

// PlayerName into `name` as xlive's export takes it (EmberSidecar.hxx PlayerNameFn): cut to `size` - 1 bytes and
// NUL-terminated; the bytes written before the NUL.
unsigned CopyPlayerName(char* name, unsigned size);

// Whether this copy plays under a test name, which stays out of the settings it saves.
bool TestCopy();

// The profile's saved displayName in `store`; empty when there is none or the settings cannot be read.
std::string SavedDisplayName(const sf4e::netplay::SettingsStore& store);

// A fresh player's name from a random number: "Player-" and its last four decimal digits ("Player-0007").
std::string FreshPlayerName(std::uint32_t random);

// The player's name in `store`: the saved displayName, or, when the settings hold none, a fresh name handed to `save`
// (a launcher-section snapshot, {"displayName": name}; false: it could not be saved, `error` says why) to keep. When the
// settings cannot be read, a fresh name for this start only: nothing is saved over settings that were not read.
using SaveLauncher = std::function<bool(const nlohmann::json& snapshot, std::string& error)>;
std::string SettledName(const sf4e::netplay::SettingsStore& store, const SaveLauncher& save);

} // namespace sfxte
