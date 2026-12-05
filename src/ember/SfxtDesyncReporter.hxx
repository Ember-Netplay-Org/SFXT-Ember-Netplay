#pragma once

// The game's side of SFxT Ember's desync report (docs/design/DESYNC_REPORTS.md in the library; SfxtDesyncReport has what
// it says). The report is written down here, as one file in Ember's settings folder (the library's DesyncSpool), and
// the launcher, which waits on the game, sends it (the library's DesyncCourier): the game never waits on the network.
//
// ReportDesync runs on the game thread as the room client's check finds the battle's first mismatch (SfxtVerification),
// so at most once per battle: it gathers what the game holds there (the room's match, both teams, the session) and
// hands it to a thread of the report's own, which does everything that can wait on a disk: it asks whether Send problem
// reports is on (nothing is written when it is off, nor past the spool's limit), hashes the sidecar for the build id,
// reads the tail of sfxt.log and writes the file. Nothing there can stall or end the game: every failure is a log line
// and no report.

#include <cstdint>

namespace sf4e {
class SessionClient;
}
namespace sfxt::battle {
class NetplayBattle;
}

namespace sfxte {

// Game thread. `frame`: the checkpoint whose hashes differ, `local` this copy's and `remote` the other player's.
void ReportDesync(const sfxt::battle::NetplayBattle& battle, const sf4e::SessionClient& client, int frame, std::uint64_t local,
                  std::uint64_t remote);

} // namespace sfxte
