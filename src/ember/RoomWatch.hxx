#pragma once

// The seats of a room's match, on the room's side (docs/design/EMBER_SPECTATE.md, "The room: watchers and the seat queue"):
// which copy fights and which watches, as one typed seat (netplay/SessionSeat: a fighter's with P1's list of watchers, or
// a watcher's), and what a watcher and P1 tell the runtime of the streams. RoomBattle asks it; the streams themselves are
// netplay/WatcherStreams (P1) and the watcher's role (netplay/RollbackSessionWatch.cxx).
//
// The room's match gives each member a slot: the fighters first (0 and 1, then at a table of pairs 2 and 3, each side's
// partner: the library's TableSeats; MatchData::Fighters), every later one watches (a table's watchers and its queue,
// which waits the game out as its watchers: the library's room model, BeginMatch). The library's runtime opens a link from
// P1 to each of them before the battles load, and enters this copy's battle for a watched game as for a fought one.
// Game thread.

#include "battle/NetplayBattle.hxx"

#include "sf4e/sf4e__RuntimeEvents.hxx"

#include <optional>
#include <string>

namespace sfxte::roomwatch {

using Endpoints = sf4e::NetplayFacade::RuntimeMatchEndpoints;

// This copy's seat in the room's match, from the runtime's endpoints: a fighter's (its pad bound to its side, the delay
// the room granted it, every other fighter's link, and on P1 the watchers: every later slot whose link came up before the start, one without
// sitting this game out rather than holding the fighters, as SF4's StartRuntimeGgpo has it), or a watcher's (P1's stream,
// and the fighters' delay for its HUD). Each link reaches its far end through the room's. Nothing, *why saying why, when
// this copy cannot take its seat; a watcher P1 left out (its link did not come up before the start) watches the next game.
std::optional<sfxt::netplay::Seat> SeatFor(const Endpoints& endpoints, sfxt::game::Lineup lineup, std::string* why);

// Each tick on P1, while its session lives: the links of the watchers it dropped or lost are ended, so each one's copy
// gives up at once (SF4's EndRuntimeSpectatorStream).
void EndDroppedLinks(sfxt::battle::NetplayBattle& battle);

// A watcher hears only of its own stream, as SF4's spectator does: lost before the game's end is known, it loses this
// game but not its place at the table, and the runtime leaves the game. Nothing is lost of a game whose end it has seen
// or the room has committed. `told` keeps it to once per game. A watcher's only.
void NoteStreamLoss(const sfxt::netplay::RollbackSession& session, bool resultSeen, bool& told);

} // namespace sfxte::roomwatch
