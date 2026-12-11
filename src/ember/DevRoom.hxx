#pragma once

// A developer's private room with no hands on the copy (docs/guides/DEV_SWITCHES.md, SFXT_DEV_ROOM), a lab build's only (the
// sidecar's composition root hands it to EmberHost and RoomBattle through SidecarLayer and NetplayDevelopment): two copies on one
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
// SFXT_DEV_ROOM=<role>,<matches>,<seat>: the seat a P1 or P2 role takes in place of its own (0 to 3).
// SFXT_DEV_TEAMS=pairs: the room's owner first makes the room one of pairs (docs/design/EMBER_2V2.md), whose seats 2 and 3
// are each side's partner, and every copy readies once all four seats are filled: four copies, four humans. =tag: the
// same, its pairs playing Tag (the table rules' pair play) in place of Scramble.
// SFXT_DEV_ROOM_TYPE=classic|arcade|king: the host opens a room of that type (the units board of a team game is Arcade's
// and King's). SFXT_DEV_LEAVE=<seconds>|seat:<seconds>: this copy leaves the room that long into its first match (a player who
// walks out mid-round; the other copy sees its opponent go), or that long after taking its seat (the room closes on a
// guest who may be inside the colour editor: SFXT_DEV_EDIT); quit:<seconds>|quit-seat:<seconds>: this copy's game quits
// instead, through ExitProcess on a thread of its own (EmberHost's exit hand-over).
//
// SFXT_DEV_ROOM=public-host|public-guest: the same in a public room on SFxT's own service, met through it instead of an
// invitation file (DevPublicRoom.hxx); SFXT_DEV_TRUST=1: a private room's copy trusts that service first, so its games
// are reported for points.
// SFXT_DEV_ROOM=watcher[,<matches>]: a third copy joins with the invitation and, once table 1 plays, takes the busy table's
// queue (or, with SFXT_DEV_WATCH=watch, Watch, then the queue once that game is over); it watches the game it waits out and
// plays its matches once the room seats it (docs/design/EMBER_SPECTATE.md, "The room: watchers and the seat queue").
// SFXT_DEV_SET=<games> on the host gives the table sets of first to that many games, whose rotation seats the queue; a
// fighter rotated off its seat is done. A watcher is a private room's only.
//
// Every step logs one "dev room:" line; a step that does not happen in time logs why and the copy stays where it is.
// Off unless SFXT_DEV_ROOM is set. Game thread (Ember's tick).
//
// SFXT_DEV_GGPO_PROXY=<file> moves a room match's GGPO socket beside the room's ports, so a user-space proxy
// (tools/udp_impair.py) can sit between this copy's GGPO and its helper, which carries the datagrams to the other copy:
// GGPO binds the room's port + 2000 and sends to the room's port + 2001, and the file gets one line
//   <room port> <helper port> <GGPO port> <GGPO's remote>
// for `udp_impair.py --b-listen <room port> --a-target 127.0.0.1:<helper port> --b-target 127.0.0.1:<GGPO port>
// --a-listen <GGPO's remote>`: the helper still hears this copy on the room's port and GGPO the other on its remote.

namespace sfxt::battle {
class NetplayBattle;
} // namespace sfxt::battle

namespace sfxt::netplay {
struct GgpoLink;
} // namespace sfxt::netplay

namespace sfxte {

// Every Ember tick once the runtime runs (EmberHost).
void TickDevRoom();

// The session's one link, moved for SFXT_DEV_GGPO_PROXY when it is set (RoomBattle, before the session starts).
void RouteThroughDevProxy(sfxt::netplay::GgpoLink& link);

// SFXT_PACE=<dead zone frames>,<gain>,<smoothing> (rung R5): the pacer's knobs, once at the install; unset, the
// battle's own (netplay::PaceTuning).
void TunePacingFromSwitch(sfxt::battle::NetplayBattle& battle);

} // namespace sfxte
