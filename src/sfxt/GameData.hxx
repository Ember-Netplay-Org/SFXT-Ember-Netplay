#pragma once
// The game data this game plays on, as two copies compare it: the Ember SFxT Patch's data fingerprint, the voice
// language and the sim class (docs/design/patch/EMBER_PATCH.md). Two copies whose fingerprints differ cannot play the
// same battle. Read once, from a thread of the sidecar's own at start (it hashes every gameplay file).
namespace sfxt {

// Logs the fingerprint ("patch=<id>-<version>;gameplay=<hash>;content=<hash>", or the three lua tables' hashes without a
// manifest, then ";voice=jpn|other", ";sim=voices|stock|unpatched" and ";guests=<state>"), the game data's release name
// and what hashing it cost.
void LogGameData();

} // namespace sfxt
