#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "LobbyHooks.hxx"
#include "LobbyPairing.hxx"

namespace sfxt {
struct OnlineBuild;
}

// The direct lobby entry's game calls (BUILD_PLAN §3 HOOKS; the rules are LobbyHooks.hxx, OnlineLobby.cxx asks). Every
// object is found from the game's own globals and checked by its vftable before a call goes through it; anything not
// as expected is a false with why (the rules then fall back to FLOW or give up), never a guess. Every call is logged
// with its arguments and its result. The game's thread only (the pad update, the lobby's main task).
// Community Fix v1.1 only (OnlineBuild's HOOKS columns).
namespace sfxt::lobby::calls {

// The build has every HOOKS column.
bool Ported(const OnlineBuild* online);
// Inside the sidecar's Detours transaction, on a ported build: SFXT_TRACE_CREATE=1 (any value but empty or 0) detours
// Game_XLive vf2 (C 0x7BC340) to log every create's 84-byte criteria, the menu's own included (DescribeCriteria).
void Attach(const OnlineBuild& online);

// This frame's view (mainMenuReady is the pad hook's: the main menu takes input).
GameView Read(bool mainMenuReady);
// Host: Game_XLive vf2 with the save's Endless create settings made into the menu's criteria (EndlessCriteria).
bool Create(std::string& why);
// Host: the root launch, as App_InviteAccepted (C 0xB36320) makes it: a shown box closed, the root's abort, Launch
// `Invitation` (whose row Flow's SwapRow takes from LobbyHooks' kEndlessEntry), the launch's out released. Refused
// before the abort when that row is missing (a miss leaves the root with no child).
bool Launch(std::string& why);

// The lobby's Ready for the room's match, the session's own (Session_XLive vf26, C 0x7BFC60) instead of the lobby
// menu's: only once the lobby runs (its step +0xA8 is 2 and its network receives, +0x8C0), and not again while the
// local player's ready bit is set (each call sends one PlayerStateChangeRequest the host re-sends).
enum class Ready { Sent, Already, NotRunning, Failed };
Ready SessionReady(void* lobbyEvent, std::string& why);

// 2V2 (LobbyPairing.hxx; OnlineBuild's 2V2 columns, Community only): the build has them.
bool PairingPorted(const OnlineBuild* online);
// The room host's queue fill: the game's own fill (C 0xBAD270) runs, then this is asked with the queue's records and
// the matchup it made, and may put another in its place (true when it did). Inside the sidecar's Detours transaction
// on a build with the 2V2 columns, Attach detours the fill when one is set.
using QueueFillOverride = bool (*)(const std::vector<QueueRecord>& queue, Matchup& matchup);
void SetQueueFillOverride(QueueFillOverride override);
// The lobby as LobbyPairing sees it, from the Endless lobby's event (OnlineBattle::LobbyEvent, the main task's this):
// false with why when an object is not the expected one.
bool ReadPairing(void* lobbyEvent, PairingView& view, std::string& why);
// The lobby menu's Form Team with that player (the LobbyEvent IListener's vf10, C 0xAA8F30), as the menu calls it.
bool FormTeam(void* lobbyEvent, uint32_t partner, std::string& why);
// The shown message box's Confirm (C 0x9DDA90 with button 2, as its pad poll calls it on the pad's 0x40), only when the
// box with this handle is up and reads the pads.
bool ConfirmBox(uint32_t handle, std::string& why);
// The shown Yes/No box answered Yes as its Yes button does (2V2-FIX): its answer (+0x54) 0, then its close (C 0x9DF830),
// whatever its default button is, only when the box with this handle is up, reads the pads and has no answer yet. A
// team request box (NOB_0209) defaults to No, so the pad's Confirm refuses the team.
bool AnswerYes(uint32_t handle, std::string& why);
// A test press (SFXT_PRESS) for the shown message box when it reads every input device instead of a pad entry (its pad
// -1, as NRC_0105 "save to My Collection?"): the box's buttons for the press's bits (menupad::BoxButton), as its poll
// presses them. Such a box never sees a press written into a pad entry. False with why when no such box takes input.
bool PressAnyPadBox(uint32_t mask, std::string& why);
// The host: that player to the back of the lobby's queue (C 0xADCB70, as the Ready countdown sends it).
bool Requeue(void* lobbyEvent, uint32_t player, std::string& why);

} // namespace sfxt::lobby::calls
