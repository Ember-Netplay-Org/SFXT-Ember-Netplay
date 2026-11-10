#pragma once

#include <string>

#include "LobbyHooks.hxx"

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

} // namespace sfxt::lobby::calls
