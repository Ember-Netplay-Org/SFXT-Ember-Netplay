#pragma once

// The game's own Rematch, in place (docs/design/EMBER_MATCH_FLOW.md "Rematch in place"): the battle's end query, and the
// "Restart" SystemMessage with which the game starts the next game in the same battle. The game sends it from
// VersusMode's result task through its own Rematch task (C 0x9A7DC0 / S 0x9AC670: build "Restart", post it to the
// battle, arm the UPDATE task again), and the battle's Match Director (C 0x8178F0 / S 0x81CAF0) answers with a
// MatchRestart Request. game/VersusRematch posts the same message, before a frame's update, so the Request is that
// frame's: the same on both machines and in every replay of it.
//
// The message is the game's SystemMessage ({vftable, the name's 16-byte inline buffer, size, capacity}, 0x1C bytes, the
// fields of its constructor C 0x423B70); the System dispatches it synchronously to its listeners (vf10, C 0x82BDB0 /
// S 0x830FA0), which is why posting it needs no queue of Ember's. Includes: BattleAddresses and the standard library.

#include "BattleAddresses.hxx"

#include <cstdint>

namespace sfxt::game {

// The battle's end (System::vf9, vtable slot 9): the win pose is over and the result screen is the battle's own. The
// VersusMode UPDATE task reads the same query to open the result menu.
bool BattleFinished(void* system);

// A "Restart" message to the battle System (System::vf10), as the game's own Rematch task sends it. False when the
// message's vftable row is absent in this exe, so the game cannot be asked to go on in place.
bool PostBattleRestart(void* system, const BattleAddresses& addresses);

} // namespace sfxt::game
