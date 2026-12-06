#pragma once

// The watchers of a room's match, on the room's side (docs/design/EMBER_SPECTATE.md, "The room: watchers and the seat queue"): which copy watches, P1's list of
// watchers, a watcher's session plan, and what a watcher and P1 tell the runtime of the streams. RoomBattle asks it; the
// streams themselves are netplay/WatcherStreams (P1) and the watching session (netplay/RollbackSessionWatch.cxx).
//
// The room's match gives each member a slot: 0 and 1 fight, every later one watches (a table's watchers and its queue,
// which waits the game out as its watchers: the library's room model, BeginMatch). The library's runtime opens a link from
// P1 to each of them before the battles load, and enters this copy's battle for a watched game as for a fought one.
// Game thread.

#include "battle/NetplayBattle.hxx"

#include "sf4e/sf4e__RuntimeEvents.hxx"

#include <optional>
#include <string>

namespace sfxte::roomwatch {

using Endpoints = sf4e::NetplayFacade::RuntimeMatchEndpoints;

// The room's slots that fight; every later one watches.
constexpr std::size_t kFighterSlots = 2;
inline bool Watches(const Endpoints& endpoints) {
	return endpoints.localSlot >= kFighterSlots;
}

// The delay the watched game's fighters were granted (room::WatchedGameDelay), which a watcher's HUD shows.
struct WatchedDelay {
	int frames = -1;
	bool own = false; // each fighter plays at their own
};

// A watcher's plan: P1's stream through the room's link. Nothing when P1 left this watcher out (its link did not come up
// before the start): it watches the next game, and *why says so.
std::optional<sfxt::battle::SessionPlan> WatchPlan(const Endpoints& endpoints, WatchedDelay& delay, std::string* why);
// P1's watchers: every later slot whose link came up before the start (one without sits this game out rather than hold
// the fighters, as SF4's StartRuntimeGgpo has it), and how long P1 waits for them.
void AddWatchers(const Endpoints& endpoints, sfxt::battle::SessionPlan& plan);

// Each tick on P1, while its session lives: the links of the watchers it dropped or lost are ended, so each one's copy
// gives up at once (SF4's EndRuntimeSpectatorStream).
void EndDroppedLinks(sfxt::battle::NetplayBattle& battle);

// A watcher hears only of its own stream, as SF4's spectator does: lost before the game's end is known, it loses this
// game but not its place at the table, and the runtime leaves the game. Nothing is lost of a game whose end it has seen
// or the room has committed. `told` keeps it to once per game.
void NoteStreamLoss(const sfxt::netplay::RollbackSession& session, bool resultSeen, bool& told);

} // namespace sfxte::roomwatch
