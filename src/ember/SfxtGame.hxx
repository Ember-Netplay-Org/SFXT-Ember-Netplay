#pragma once

// Street Fighter X Tekken under Ember's runtime: the library's game adapter (sf4e/sf4e__GameAdapter.hxx), defined once by
// SfxtGame.cxx as ember::game::Game(). What SFxT Ember offers so far is Ember's shell and its rooms: no Training, no
// replays, no in-game themes and no music player (the library's Absent* services), no watching, no pad setup. A room's
// match is refused with the runtime's own notice until the battle is built (Battle::Enter, EMBER_SHELL.md).

#include <string>

namespace sfxte {

// The build id rooms match on: SFxT Ember's version, the exe's build, the game data's fingerprint (sfxt/GameData.hxx:
// the patch, the voices, the guests) and the roster's (SfxtRoster.hxx), as "sfxt/<version>/<hash>"; null until the
// game data's fingerprint has been read, which a thread of the sidecar does at start. Fixed once given. Any thread.
const std::string* ReadBuildId();

// The settings still queued are written and the preferences' writer stops: once, as the game exits (EmberHost).
void StopPreferences();

} // namespace sfxte
