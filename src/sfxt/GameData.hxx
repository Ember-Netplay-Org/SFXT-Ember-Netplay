#pragma once
// The game data this game plays on, as two copies compare it: the Ember SFxT Patch's data fingerprint, the voice
// language and the sim class (docs/design/patch/EMBER_PATCH.md). Two copies whose fingerprints differ cannot play the
// same battle. Read once, from a thread of the sidecar's own at start (it hashes every gameplay file).
#include <string>

namespace sfxt {

// The roster of this game's data (docs/design/EMBER_CUSTOM_FIGHTERS.md): reads the const.lua the game will read
// (patch\CMN\boot\game\const.lua, the overlay's copy when it is served) and gives the fighters it lists to the roster,
// which takes the ones after its built-in fighters as custom fighters (roster::Adopt). One log line says what was
// found. DllMain, once the overlay's hooks are in and before anything of Ember reads the roster.
void LoadRoster();

// Logs the fingerprint ("patch=<id>-<version>;gameplay=<hash>;content=<hash>", or the three lua tables' hashes without a
// manifest, then ";voice=jpn|other", ";sim=voices|stock|unpatched", ";guests=<state>" and, in a game with custom
// fighters, ";custom=<hash of their data>": CustomFighterData.hxx), the game data's release name and what hashing it cost.
void LogGameData();

// The fingerprint LogGameData read, or null until it has (it runs on a thread of its own at start). Any thread.
const std::string* ReadDataFingerprint();
// Its data part alone, without the voice language and the guests: what the game draws (the costume pictures' stamp,
// SfxtLookCache). Null until read. Any thread.
const std::string* ReadDrawnDataFingerprint();

} // namespace sfxt
