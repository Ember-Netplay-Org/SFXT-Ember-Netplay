#pragma once

// The rollback core's one entry for the sidecar, its composition root (src/sfxt/Sidecar.cxx): kept apart from
// RoomBattle.hxx so the sidecar sees none of the core's headers (it has its own copies of some of them, under the same
// names), as lab/LabInstall.hxx is for the lab.

namespace sfxt::battle {
class PadSource;
}

namespace sfxte {

// RoomBattle::Install on the process's RoomBattle: room matches play under the rollback core from now on. `pads` (null:
// this machine's controller) plays this machine's side.
bool InstallRoomBattles(sfxt::battle::PadSource* pads);

} // namespace sfxte
