#pragma once
// The room's link to the sidecar (EMBER-UI): this machine's Ember room (ember::Online over room::Client, BUILD_PLAN
// I12) on EmberNet, for SF4 Ember's Online Play UI in the overlay (RoomOverlay.cxx). The room and its UI are Ember's;
// the battle is the netcode side's: the game's online battle with GGPO on its online hooks (SC2), FLOW walking the
// game's menus underneath. This header is the small interface between the two, and says what each side calls.
//
// The UI side (RoomOverlay.cxx) calls Frame while the overlay is open, FrameCurtain while it covers the game's menus,
// and FrameSfxt in place of both for SFXT_SHELL=sfxt.
// The netcode side (ROOM-BATTLE: Sidecar.cxx, OnlineLobby.cxx, OnlineBattle.cxx; BUILD_PLAN "EMBER-UI" items 1-4):
//   - every line EmberNet_PollLine returns goes to OnLine first (lobby::OnLine passes them on, so both of the
//     sidecar's line pumps do already); a line it takes is the room's alone;
//   - Pump once a frame whether the overlay is open or not, so the room's lines flow during a battle;
//   - the room's match is the next online battle (room/RoomBattle.hxx, kept here): its fighters press the game's
//     lobby Ready (LobbyFrame) once every member of the match is in the lobby (MemberLobby, the members' `lobby here`
//     lines), its battle's plan, end and cancel come back (BattlePlanned, BattleOver, BattleCancelled), and the result
//     goes to the room (the winning side, a draw, or Failed and why); the room then rotates and starts the next one;
//   - BETA6: the players pick in the game's own select and stage select (no room picks go in);
//   - while Curtain, Ember's screens stay over the game's menus (DrawCurtain in RoomOverlay.hxx).
#include "room/RoomBattle.hxx"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sfxt::roomlink {

// A line from EmberNet: true when it is a room line (taken), false for the channel's other readers.
bool OnLine(int from, const std::string& line);
// The bridge's members into the room, the room's lines out, its matches into the battle glue.
void Pump();
// This machine left its room outside the room's own Leave (the F9 window's test match takes the bridge over): the room
// side ends now, logged as `room: this machine left: <why>`, not later as "the host left". The caller runs the bridge.
void LeftHere(const char* why);
// How this machine's battle of `match` ended (the glue below calls it; a fighter's report is the room's).
void Report(std::uint32_t match, room::Outcome outcome, const std::string& why = {});
// FLOW is taking this machine through the game's menus for its room: Ember's screens should cover them. Not the lobby
// screen itself (BETA3: the room board opens there with its input, ui/Cursor.hxx EmberScreens), nor (BETA5) the room's
// match in the lobby's select and versus: those show, and the battle is never covered.
bool Curtain();
// The game's menus are FLOW's and the room's now, not the player's: the walk (Curtain), and for a watcher of the room's
// match the lobby's select and versus (BETA6: a fighter's are its own). The caller leaves out the online battle itself.
bool HoldsMenus();

// The game's Endless lobby this frame (the game's thread; open: on its lobby screen): true while this machine should
// be Ready there (RoomBattle::WantsReady).
bool LobbyFrame(bool open);
// A member said it is on the lobby screen or left it (`lobby here` / `lobby away`), or its seat went down (false).
void MemberLobby(int seat, bool here);
// The online battle: its decided plan's machines (seat, slot mask) and side 0's slot count (room::Side0Slots, 0
// unknown), its end (OnlineBattleLog's Winner), its cancel.
void BattlePlanned(int battle, const std::vector<room::PlannedMachine>& machines, int side0Slots);
void BattleOver(int battle, int winnerSide);
void BattleCancelled(int battle, const std::string& why);

// The delay this machine plays the room's running match at, by the room's delay policy (ember::MatchDelay): 0 for Auto
// or no match. The sidecar's DELAY takes it as the room choice (Room.cxx RoomInputDelay, net::ChooseDelay), under
// SFXT_DELAY.
int InputDelay();
// The player's Settings > interface scale (1 to 1.5), over the picture's own scale (RoomOverlay.cxx Prepare).
float InterfaceScale();
// 2V2: the room's running match as the game's lobby should pair it (room::LobbySeatsOf; LobbyPairing.hxx): false when
// the room runs none (or this machine has not seen it start).
bool MatchLineup(bool& pairs, std::array<int, 4>& seats);

// BETA4: the curtain's line during the game's select and versus (its screens stay black under the curtain): while
// the game's "Waiting for player(s)" (ID_DLG_NOB_0405) shows, the match's other machines by name; else the picking.
std::string SelectStatus(bool waiting);

// The UI side: one frame of Ember's shell over the room, between ImGui's NewFrame and Render.
void Frame();
// One frame of the room board over the game's menus: with no input while they are FLOW's (Curtain), with the player's
// (`input`, BETA3: the room board open over the game's Endless lobby) as Frame.
void FrameCurtain(bool input);
// SFXT-SHELL (I11 SFXT_SHELL=sfxt): one frame of SFxT's own screens (src/sfxt/ui/shell) over the same room and pump;
// `input` false while the game's menus are FLOW's, as FrameCurtain. The netcode side above is the same whichever shell
// draws.
void FrameSfxt(bool input);

} // namespace sfxt::roomlink
