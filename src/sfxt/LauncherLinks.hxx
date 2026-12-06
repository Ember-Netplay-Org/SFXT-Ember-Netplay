#pragma once

// The links a browser hands to SFxT Ember's launcher (--join-link "<uri>", the ember-sfxt:// scheme the launcher
// registers): a room, a tournament match, a public room, a Discord connect. The kinds and their parsers are the
// library's (common/LaunchLink.hxx), as for SF4 Ember; SFxT has no replays, so a replay link is no link. A link goes to
// the running game through the library's mailboxes, or into the environment of the game the launcher starts (the
// library's runtime reads both: sf4e__NetplayRuntime.cxx, which SFxT Ember's sidecar links).
//
// Pure parts here (tested without Windows); the game's window is in LauncherLinks.cxx.

#include <string>

#include "common/LaunchLink.hxx"

namespace sfxt {
namespace launcherlinks {

// The option that carries the link: the scheme's registered command is `<launcher> --join-link "%1"`.
inline constexpr const wchar_t* kJoinLinkOption = L"--join-link";

// The link `uri` names, none when it is no SFxT Ember link (another scheme, a replay link, anything the parsers refuse).
inline sf4e::launch_link::Link Read(const std::string& uri) {
	return sf4e::launch_link::Parse(uri, [](const std::string&) { return std::string(); });
}

// What the launcher's log says of a start or a hand-over from a link: the kind, never a code or an ID.
inline const char* Kind(const sf4e::launch_link::Link& link) {
	if (!link.room.empty()) return "room link";
	if (link.match.Valid()) return "tournament match link";
	if (link.publicRoom.Valid()) return "public room link";
	if (!link.connectBridge.empty()) return "Discord connect link";
	return "no link";
}

// After a link was handed to the running game (platform::DeliverLaunchLink): the player started this from a browser, which
// is still in front, so the game's window (process `pid`, none when 0) is brought forward, or its taskbar button flashes.
void FocusGame(unsigned long pid);

} // namespace launcherlinks
} // namespace sfxt
