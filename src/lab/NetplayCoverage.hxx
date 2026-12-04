#pragma once

// The lab's coverage line (lab/Coverage) for a room's netplay match (lab builds, always on): what each battle exercised,
// so a two-copy set can say which floor transitions, double KOs, draws and director tallies it reached. The scene
// machine's request is read at every first play of a frame (a frame newer than any played before in the session): a
// replay puts the request back and plays it again, which must not count twice. A first play that a rollback then
// corrected counts as played (rare: a transition the other side's input took back). The stage's signals and messages
// come through the battle's signal watch, which sees only live frames' posts; tags, Cross Assault entries, the moves'
// kinds and the gauge are read from the fighters and teams at the same first plays (lab/TeamWatch).
// Declared apart from Coverage.hxx so the sidecar sees none of the core's headers.

#include <memory>

#include "netplay/NetplayLog.hxx"

namespace sfxt::battle {
class GameBattle;
class SaveWatch;
} // namespace sfxt::battle

namespace sfxt::lab {

// The coverage watch around `inner` (the frame record or the present probe, or null), which it passes every call on to;
// NetplayLab owns it.
std::unique_ptr<battle::SaveWatch> MakeNetplayCoverage(battle::GameBattle& game, battle::SaveWatch* inner, netplay::LogSink log);

} // namespace sfxt::lab
