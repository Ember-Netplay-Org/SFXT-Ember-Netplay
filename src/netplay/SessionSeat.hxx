#pragma once

// Who this machine is in a session: the one typed answer, from the room's side (ember/RoomWatch's SeatFor) down to the
// session's role (RollbackSession). Each seat carries only its own fields:
//   FighterSeat   this machine fights as GGPO player `player` of `machines` (two in a 1v1, four at a table of pairs:
//                 docs/design/EMBER_2V2.md), each other machine at its endpoint in `peers`; P1 of a 1v1 also streams to
//                 the room's watchers
//   WatcherSeat   this machine watches: `link` reaches P1's stream (docs/design/EMBER_SPECTATE.md, "The watching session")
//   SyncTestSeat  GGPO's own synctest backend over the session's callbacks, both players local (the tests and the lab)
//   ReplaySeat    a replay played again: the inputs of each frame as recorded, with no GGPO and no peer
//                 (docs/design/EMBER_REPLAYS.md, "Playback")
// RollbackSession::Start takes a seat as it is; a seat that cannot start says why (Refusal).

#include "LateInputs.hxx"
#include "SfxtInput.hxx"
#include "WatcherStreams.hxx"

#include "SpectatorPolicy.hxx"

#include <array>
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

// This machine's GGPO port and one other end: a watcher's P1 stream, or the fighter across a fighter's (LinkOf).
struct GgpoLink {
	std::uint16_t localPort = 0;
	Endpoint remote;
};

struct FighterSeat {
	// This machine's GGPO player, in the room's seat order (the library's TableSeats): 0 P1 and 1 P2, then at a table of
	// pairs 2 P1's partner and 3 P2's partner. Its side is player % 2.
	int player = 0;
	int machines = kMinMachines; // the playing machines: 2, or 4 at a table of pairs
	int inputDelay = 2;          // frames, 0 .. sf4e::InputDelayWireCeiling
	std::uint16_t localPort = 0;
	// Each other playing machine's endpoint, by GGPO player; this machine's and those from `machines` on unused.
	std::array<Endpoint, kMaxMachines> peers{};
	// P1's in a 1v1: the room's watchers it streams to, and how long it waits for one to synchronize once a fighter has.
	// A table of pairs is not watched: GGPO's spectator stream holds two machines' inputs (Refusal).
	std::vector<WatcherStreams::Watcher> watchers;
	std::uint64_t watcherSyncDeadlineMs = sf4e::SpectatorPolicy::SyncDeadlineMs;

	int Side() const { return player % 2; }
	// The player across: the other side's player in this one's place (the leads face each other, so do the partners).
	int Across() const { return player ^ 1; }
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

// Optional game-thread controls owned by the viewer for the duration of this seat.
// A recording played by a diagnostic tool needs neither a clock nor a player.
class ReplayDriver {
public:
	virtual ~ReplayDriver() = default;
	virtual int Frames(int cursor, bool fight) = 0;
	virtual bool FollowingFile() const = 0;
	// Each playable file frame, including those inside a seek batch.
	virtual void ObserveInput(int frame) = 0;
	virtual void Drive(FrameRecord& record, const SfxtInput& local) const = 0;
};
struct ReplaySeat {
	std::vector<FrameRecord> frames; // each frame as it was played, from frame 0 (a replay file's); at least one
	// On time (a player's replay): every frame played as recorded, once. Late (a lab build's rollbacks on a recorded 1v1):
	// one side's inputs come as a GGPO peer's do, the frames after its last input in play on GGPO's guess, and a frame the
	// record then contradicts is loaded and played again (LateInputs.hxx).
	LateSide late;
	ReplayDriver* driver = nullptr;
	// Headless diagnostics and late-input rollback tests need the simulated input path.
	bool NativeWatch() const { return driver && !late.frames; }
};

using Seat = std::variant<FighterSeat, WatcherSeat, SyncTestSeat, ReplaySeat>;

// Why `seat` cannot start a session, or nothing.
std::optional<std::string> Refusal(const Seat& seat);
// "P1", "P2", "P1's partner", "P2's partner": how logs name a fighter's GGPO player (FighterSeat::player).
std::string PlayerLabel(int player);
// A fighter's PlayerLabel, "a watcher", "the synctest", "a replay": how logs name this machine.
std::string Label(const Seat& seat);
// The seat's port and one link's far end (a watcher's P1 stream, a fighter's fighter across; a table of pairs' fighter
// has two more), or nothing (the synctest and a replay have none).
std::optional<GgpoLink> LinkOf(const Seat& seat);
// Runs `change` on the seat's one link (a watcher's, or a 1v1 fighter's to the fighter across) and keeps what it made of
// it: a lab build's route through a proxy. False, and nothing runs, for a seat with none or more than one (the synctest, a
// replay, a table of pairs' fighter).
bool ChangeOneLink(Seat& seat, void (*change)(GgpoLink& link));
// The playing machines the seat's session synchronizes: a fighter's, else two (a watched or replayed game is a 1v1).
int MachinesOf(const Seat& seat);

} // namespace sfxt::netplay
