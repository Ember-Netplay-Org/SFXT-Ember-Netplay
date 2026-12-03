#pragma once

// SFxT's answer to the library's Battle (sf4e/sf4e__GameAdapter.hxx): a room's match becomes a game::BattleLaunch
// (RoomLaunch's BattleLaunchFromRoom) and the battle that plays it. Without the rollback core, only the developer's
// local battle plays it (SFXT_LOCAL_MATCH=1, LocalMatch); otherwise the match is refused with the runtime's notice
// (UnsupportedMatch), as M2 refused it. Game thread.

#include "sf4e/sf4e__GameAdapter.hxx"

namespace sfxte {

ember::game::Battle& RoomBattleSide();

// Every outer tick (EmberHost's GameTick::PollBattle).
void PollBattle();

} // namespace sfxte
