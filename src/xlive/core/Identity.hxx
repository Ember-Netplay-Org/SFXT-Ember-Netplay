// Who this xlive signs in as: the one local user the game's saves and DLC loader need. Nothing here leaves the PC (there
// is no online mode to send it to) and nothing reads the Windows user name or the machine.
//
//   XUID: a fixed one in the online range (the game wants a nonzero one: an online XUID of 0 ends its DLC loader with
//         no content, XLIVE_API §10a). The save path asks for kOfflineXuid instead (XLIVE_API §1.2), as it always did.
//   name: the player name saved in Settings (ember-settings.json in the data folder), else "Player".
#pragma once

#include "SettingsFile.hxx"
#include "XliveTypes.hxx"

#include <optional>
#include <string>

namespace xlive {

constexpr XUID kLocalXuid = (0x0009ull << 48) | 1;   // the online range, as XLLN's was (0x00090000321b3188)
constexpr const char* kDefaultUserName = "Player";

struct Identity {
	XUID xuid = kLocalXuid;
	std::string name = kDefaultUserName;   // ASCII, at most kMaxUserName characters
};

// A player name as the game shows it, the room's own rule (room::CleanName): printable ASCII without the spaces around
// it, cut to kMaxUserName; nothing when nothing is left.
std::optional<std::string> DisplayName(const std::string& name);
// player.displayName of an ember-settings.json document (the sidecar's EmberSettings, version 1); nothing when the
// text is not that document, or the name is not one the sidecar loads (text, 1..31 bytes, no control bytes).
std::optional<std::string> SavedDisplayName(const std::string& json);

Identity MakeIdentity(const std::optional<std::string>& savedName);
// MakeIdentity over the settings file in the data folder (SFXT_DATA_DIR, else %APPDATA%\sfxt), if there is one.
Identity IdentityFromSettings();

} // namespace xlive
