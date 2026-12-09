#pragma once

// The rollback core's one entry for the sidecar, its composition root (src/sfxt/Sidecar.cxx): kept apart from
// RoomBattle.hxx so the sidecar sees none of the core's headers (it has its own copies of some of them, under the same
// names), as lab/LabInstall.hxx is for the lab.

#include <string>

namespace sfxt::battle {
class GameBattle;
class NetplayBattle;
class PadSource;
class SaveWatch;
} // namespace sfxt::battle

namespace sfxt::netplay {
struct GgpoLink;
} // namespace sfxt::netplay

namespace sfxte {

// What a lab build lends a room's match (lab/NetplayBot, lab/NetplayRecord, SFXT_LAB_SOUND, the dev room's SFXT_PACE and
// SFXT_DEV_GGPO_PROXY, SFXT_DEV_DESYNC); a player build lends nothing.
struct NetplayDevelopment {
	sfxt::battle::PadSource* pads = nullptr;                                       // null: this machine's controller
	sfxt::battle::SaveWatch* (*watchSaves)(sfxt::battle::GameBattle& game) = nullptr; // null, or null back: no watch
	bool soundDetail = false; // the sound module's detail lines (one per play, real start and stop), not only its tallies
	void (*tuneBattle)(sfxt::battle::NetplayBattle& battle) = nullptr;   // once, at the install: the pacer's knobs
	void (*routeSession)(sfxt::netplay::GgpoLink& link) = nullptr;       // each match's one link before its session starts
	int desyncFrom = -1; // a forced desync: this copy's checkpoint hashes from this GGPO frame on are changed; -1 none
};

// RoomBattle::Install on the process's RoomBattle: room matches play under the rollback core from now on.
// `matchStarted` is told every match's start (the port base's guests' caches). Replays are recorded into
// `dataDir`\replays (none with an empty `dataDir`).
bool InstallRoomBattles(void (*matchStarted)(), const NetplayDevelopment& development, const std::wstring& dataDir);

// The room match's battle phase ("running", "finished"...), or null with none: the hang watchdog's line (any thread; a
// name only).
const char* RoomBattlePhaseName();

} // namespace sfxte
