#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>

#include "LobbyFlow.hxx"

// Room to lobby, wired to the game (BUILD_PLAN §3 FLOW and HOOKS; the rules are LobbyFlow.hxx and LobbyHooks.hxx). One
// lobby::Flow and one lobby::Direct for the process, behind a lock: the pad update, the flow rows and the menu poll run
// on the game's thread, the overlay and the line pump on Present's.
namespace sfxt::lobby {

// Inside the sidecar's Detours transaction (AttachMatchHooks): the ONLINE BATTLE menu's poll hook, on a build whose
// OnlineBuild row has the FLOW addresses.
void AttachHooks();
// A native room was hosted or joined (the room overlay's Host/Join, SFXT_ROOM at boot); the room was left.
void RoomStarted(bool host);
void RoomLeft();
// FLOW is walking the game's menus for the room (MainMenu to Joining), or the direct entry runs (Direct): Ember's
// screens cover them (RoomLink Curtain).
bool Walking();
// In the game's Endless lobby's subtree for the room (the lobby, its select, versus and battle): RoomLink's Curtain.
bool InEndless();
// BETA3: on the Endless lobby's own screen for the room (what this machine's `lobby here` says), for the room's start.
bool OnLobbyScreen();
// BETA3: the room board's status for the way to the lobby: what this machine waits for now (empty when nothing), and
// why it gave up (empty unless it did; logged, and sent once as a problem report by Pump).
std::string Progress();
std::string GaveUp();
// ROOM-BATTLE: the lobby's Ready for the room's match goes no sooner than this after the lobby screen opened (its
// slide-in; after a battle, the result's way back), and again this often while the room wants it (RoomLink LobbyFrame).
constexpr uint32_t kLobbySettleMs = 3000, kLobbyReadyEveryMs = 2000;
// One main menu pad frame (Match.cxx): the button to press for the player now, 0 for none.
uint32_t MainMenuPress(bool menuReady, Cursor cursor);
// HOOKS: every pad frame (Match.cxx, after MainMenuPress; mainMenuReady false off the main menu): the direct entry's
// view of the game, its calls (LobbyCalls.hxx) and budgets while Flow is in its Direct stage. Nothing otherwise.
void DirectFrame(bool mainMenuReady);
// The game's notices are answered for the player now (Flow::AnswersNotices; Match.cxx, every pad frame).
bool AnswersNotices();
// Every mode-flow row lookup (Match.cxx FlowRowHook): the row to take instead, or null for the game's own.
const Row* SwapRow(const char* state, const char* kind, const char* message);
// Every overlay frame: the stage budgets, the log lines, closing the room overlay on the way to the lobby, and the
// host's lobby line. EmberNet's lines are read by the battle's pump (Sidecar.cxx PumpEmberNet), which hands the lobby
// its share (OnLine).
void Pump();
// A line the battle's pump read (Sidecar.cxx PumpEmberNet): the lobby's share of it.
void OnLine(int seat, const std::string& line);
// 2V2-FIX: the newest matchup of the Endless lobby this machine ran (LobbyEvent +0x8E0: side 0 {point, partner}, side
// 1 {point, partner}, 0xFFFFFFFF empty), the one its next battle is built from (root +0xE8, LOBBY_HOOKS §11.1);
// nothing before a lobby ran with the pairing on (SFXT_LOBBY_PAIRING, the 2V2 columns).
std::optional<std::array<uint32_t, 4>> BattleMatchup();

} // namespace sfxt::lobby
