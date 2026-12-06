#pragma once

// A lab build's forced desync (SFXT_DEV_DESYNC, docs/guides/DEV_SWITCHES.md), the room client's desync check's lab seam
// (SfxtVerification.cxx). No includes: the sidecar's composition root (src/sfxt/Sidecar.cxx) sees none of the core's
// headers.

namespace sfxte::verification {

// This copy's checkpoint hashes from GGPO frame `from` on are changed before they are sent or compared, so both players'
// checks find a mismatch as they would a real one, and its report is a test's (MismatchOf). The lab's composition root
// sets it once, before Ember starts; a player build never does, and its check holds no such frame.
void ForceDesyncFrom(int from);

} // namespace sfxte::verification
