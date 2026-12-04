// Who this xlive signs in as: the one local user the game's saves and DLC loader need. Nothing here leaves the PC (there
// is no online mode to send it to) and nothing reads the Windows user name or the machine.
//
//   XUID: a fixed one in the online range (the game wants a nonzero one: an online XUID of 0 ends its DLC loader with
//         no content, XLIVE_API §10a). The save path asks for kOfflineXuid instead (XLIVE_API §1.2), as it always did.
//   name: the name Ember's sidecar gives (EmberSidecar.hxx: the player's Ember profile name), else "Player".
#pragma once

#include "EmberSidecar.hxx"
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
// The name `sidecar` gives (null: no sidecar loaded, or one without the export); nothing when it gives none.
std::optional<std::string> SidecarName(sidecar::PlayerNameFn sidecar);

Identity MakeIdentity(const std::optional<std::string>& name);
// MakeIdentity over the name of the sidecar loaded in this process, under either of its names, if there is one
// (EmberSidecar.hxx).
Identity IdentityFromSidecar();

} // namespace xlive
