#pragma once

// A developer's private room with no hands on the copy (docs/guides/DEV_SWITCHES.md, SFXT_DEV_ROOM): two copies on one
// machine meet in a private room and play a set of matches through Ember's shell exactly as the room's controls would
// send them, but every press is a runtime command sent from here, and the invitation travels by FILE instead of the
// clipboard. A two-copy netplay run then needs no global input (no pad, keys, mouse, focus or clipboard) and can run in
// sets, unattended, beside other people's runs. The recipe is the library's room self-test's (sf4e__SelfTest__Room.cxx):
//
//   host   opens a private room with this copy's settings (the delay fixed at SFXT_DEV_DELAY, one round of 30 s unless
//          SFXT_DEV_RULES says otherwise), writes the invitation to the file SFXT_DEV_INVITE names, takes Player 1's seat
//   guest  saves the same settings, waits for that file, joins with it, takes Player 2's seat
//   both   Ready with the picker's pick (the shell's own AddPick: the team and stage the copy's picker holds), again after
//          each match, until SFXT_DEV_ROOM's count of matches has been played; then "dev room: done"
//
// Every step logs one "dev room:" line; a step that does not happen in time logs why and the copy stays where it is.
// Off unless SFXT_DEV_ROOM is set. Game thread (Ember's tick).

namespace sfxte {

// Every Ember tick once the runtime runs (EmberHost).
void TickDevRoom();

} // namespace sfxte
