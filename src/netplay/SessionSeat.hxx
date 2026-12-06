#pragma once

// Who this machine is in a session: the one typed answer, from the room's side (ember/RoomWatch's SeatFor) down to the
// session's role (RollbackSession). Each seat carries only its own fields:
//   FighterSeat   this machine fights as GGPO player `side` over `link`; P1 (side 0) also streams to the room's watchers
//   WatcherSeat   this machine watches: `link` reaches P1's stream (docs/design/EMBER_SPECTATE.md, "The watching session")
//   SyncTestSeat  GGPO's own synctest backend over the session's callbacks, both players local (the tests and the lab)
//   ReplaySeat    a replay played again: the inputs of each frame as recorded, with no GGPO and no peer
//                 (docs/design/EMBER_REPLAYS.md, "Playback")
// RollbackSession::Start takes a seat as it is; a seat that cannot start says why (Refusal).

#include "SfxtInput.hxx"
#include "WatcherStreams.hxx"

#include "SpectatorPolicy.hxx"

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace sfxt::netplay {

struct Endpoint {
	std::string host; // dotted IPv4: GGPO takes nothing else
	std::uint16_t port = 0;
};

// This machine's GGPO port and the other end: the other fighter, or P1's stream.
struct GgpoLink {
	std::uint16_t localPort = 0;
	Endpoint remote;
};

struct FighterSeat {
	int side = 0;       // this machine's GGPO player: 0 P1, 1 P2
	int inputDelay = 2; // frames, 0 .. sf4e::InputDelayWireCeiling
	GgpoLink link;
	// P1's: the room's watchers it streams to, and how long it waits for one to synchronize once a fighter has.
	std::vector<WatcherStreams::Watcher> watchers;
	std::uint64_t watcherSyncDeadlineMs = sf4e::SpectatorPolicy::SyncDeadlineMs;
};

struct WatcherSeat {
	GgpoLink link;
	// The delay the room granted the watched game's fighters (room::WatchedGameDelay), which the watcher's HUD shows: the
	// watching session itself plays at none. -1: not known.
	int fightersDelay = -1;
	bool ownDelays = false; // each fighter plays at their own
};

struct SyncTestSeat {
	int distance = 1; // frames GGPO's synctest replays every frame, at least one
};

struct ReplaySeat {
	std::vector<FrameInputs> frames; // the inputs the game got on each frame from frame 0 (a replay file's); at least one
};

using Seat = std::variant<FighterSeat, WatcherSeat, SyncTestSeat, ReplaySeat>;

// Why `seat` cannot start a session, or nothing.
std::optional<std::string> Refusal(const Seat& seat);
// "P1", "P2", "a watcher", "the synctest", "a replay": how logs name this machine.
std::string Label(const Seat& seat);
// The seat's link to the other end, or null (the synctest and a replay have none).
GgpoLink* LinkOf(Seat& seat);

} // namespace sfxt::netplay
