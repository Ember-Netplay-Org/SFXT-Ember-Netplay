#pragma once

// A lab build's forced desync (SFXT_DEV_DESYNC, docs/guides/DEV_SWITCHES.md), the room client's desync check's lab seam
// (SfxtVerification.cxx). No includes of the core's: the sidecar's composition root (src/sfxt/Sidecar.cxx) sees none of
// its headers.

#include <string>

namespace sfxte::verification {

// This copy's checkpoint hashes from GGPO frame `from` on are changed before they are sent or compared, so both players'
// checks find a mismatch as they would a real one, and its report is a test's (MismatchOf). With `part` (a name as the
// report gives it: "E12 camera", "Chara::Detail::Actor"), that part's sum changes with them, so the report names it, and
// the first hashed byte of each of its entries in this copy's report, so the two reports pair on those bytes
// (tools/desyncpair.py); empty: the hashes alone. The lab's composition root sets it once, before Ember starts; a player build never does, and its
// check holds no such frame.
void ForceDesyncFrom(int from, std::string part);

} // namespace sfxte::verification
