#pragma once

// A developer's netplay battle between N copies with no room (docs/design/EMBER_2V2.md, the step between stage 2 and the
// room): each copy plays the developer launch (SFXT_FORCE_PICKS, SFXT_FORCE_PAIRS=scramble|tag for two humans a side) as GGPO player
// <me> of <machines>, every copy on this PC at 127.0.0.1:<base port + its player number>, through the rollback core's own
// NetplayBattle exactly as a room's match would (only the room's links and its facts are not there). A lab build's only:
//
//   SFXT_DEV_MESH=<me>,<machines>,<base port>[,<matches>]    me 0..machines-1, machines 2..4 matching the lineup; matches default 1
//   SFXT_DEV_DELAY=<frames>                                   the input delay (default 2)
//   SFXT_MESH_REMATCHES=<count>                               in-place rematches per launch (0..20, default 0)
//
// At the main menu, with the developer launch armed, the battle is armed for it on the developer seed (SFXT_LAB_SEED or
// 5EED0000); the harness enters Versus (command.txt "versus"). Once the battle has loaded, the session starts with the
// plan above, its GGPO players in a room's seat order (P1, P2, then each side's partner: battle/DirectorSlots RoomSeats,
// as a room's match has them). Each match logs "dev mesh: match <n> ended
// (<how>)" and the copy goes on to the next; after the last, "dev mesh: done". The checkpoints are NetplayBattle's lines.
// Off unless SFXT_DEV_MESH is set. Game thread (Ember's tick).

namespace sfxte {

// Every Ember tick once the runtime runs (from TickDevRoom).
void TickDevMesh();

} // namespace sfxte
