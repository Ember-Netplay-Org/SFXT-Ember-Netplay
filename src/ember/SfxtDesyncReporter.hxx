#pragma once

// The game's side of SFxT Ember's desync report (docs/design/DESYNC_REPORTS.md in the library; SfxtDesyncReport has what
// it says). The report is written down as one file in Ember's settings folder (the library's DesyncSpool) and the
// launcher, which waits on the game, sends it (the library's DesyncCourier): the game never waits on the network.
//
// ReportDesync runs on the game thread as the room client's check finds the battle's first mismatch (SfxtVerification),
// so at most once per battle: it gathers what the game holds there (the room's match, both teams, the session) and hands
// the report to the library's DesyncWriter, whose thread does everything that can wait on a disk (the Send problem
// reports gate, the build id, sfxt.log's tail, the file).

#include "battle/BattleImages.hxx"
#include "netplay/CheckpointParts.hxx"
#include "platform/DesyncReport.hxx"

#include <cstdint>
#include <span>

namespace sf4e {
class SessionClient;
}
namespace sfxt::battle {
class NetplayBattle;
}
namespace sfxt::game {
struct BattleLaunch;
}

namespace sfxte {

// Where the check found the desync: the battle, the room client, the room's match as this copy launched it (null when not
// known), and who saw it (verification::MismatchOf).
struct DesyncSite {
	const sfxt::battle::NetplayBattle& battle;
	const sf4e::SessionClient& client;
	const sfxt::game::BattleLaunch* launched;
	sf4e::reports::desync::Seen seen;
};

// The checkpoint whose hashes differ: its frame, this copy's hash, part sums (null: none kept) and save as its hash read
// it, bytes and all (battle::CheckpointImages; empty: no longer kept), and the other copy's hash and part sums.
struct CheckpointMismatch {
	int frame = 0;
	std::uint64_t local = 0, remote = 0;
	const sfxt::netplay::PartSums* localParts = nullptr;
	std::span<const std::uint32_t> remoteParts;
	std::span<const sfxt::battle::ImagePart> localImage;
};

// Game thread. Logs the parts that differ ("desync: Parts that differ: ...") and writes the report down, with this copy's
// hashed bytes of those parts (SfxtDesyncReport's BytesDetail).
void ReportDesync(const DesyncSite& site, const CheckpointMismatch& mismatch);

} // namespace sfxte
