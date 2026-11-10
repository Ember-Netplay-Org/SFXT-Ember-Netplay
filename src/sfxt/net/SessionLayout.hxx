// The GGPO session of one online battle, from its battle plan (BUILD_PLAN §2 I4, I8, D3): what this machine opens and
// whom it adds, before any GGPO call. One GGPO player per fighting machine in the plan's player_num order, a 4-byte
// input (two u16 pads, PadPack.hxx), this machine's GGPO socket on B+9, and every other member reached at
// 127.0.0.1:B+10+seat, the port its own bridge (or the hub) binds for that seat and relays to the member's B+9:
//   - a fighting machine: ggpo_start_session(N, 4, B+9), one LOCAL player (itself), a REMOTE per other machine;
//   - the GGPO host (player 1) also adds every spectator as GGPO_PLAYERTYPE_SPECTATOR before synchronising;
//   - a spectator: ggpo_start_spectating(N, 4, B+9, "127.0.0.1", B+10+hostSeat).
// Pure: the plan, the seat and the port base in, the layout (or why there is none) out. Header-only, no Windows, game
// or GGPO includes, so the unit tests check every case without a socket.
#pragma once

#include "PadPack.hxx"
#include "SlotMap.hxx"

#include <cstdint>
#include <string>
#include <vector>

namespace sfxt::net {

// I4: offsets from the instance's port base B.
constexpr int kGgpoPortOffset = 9;    // the sidecar's GGPO socket
constexpr int kRemotePortOffset = 10; // + seat: the bridge's endpoint for that seat
// D3: one machine's input.
constexpr int kMachineInputBytes = 4;
// GGPO hands a spectator at most GAMEINPUT_MAX_BYTES (9) x GAMEINPUT_MAX_PLAYERS (2) bytes a frame; with D3's inputs 4
// machines take 16 of them.
constexpr int kSpectatorFrameBytes = 18;
static_assert(kMaxSlots * kMachineInputBytes <= kSpectatorFrameBytes, "D3: 4 machines x 4 B fit a spectator frame");
// GGPO_MAX_PLAYERS: one player per machine, and a machine owns at least one of the 4 slots.
constexpr int kMaxMachines = kMaxSlots;
// I11's disconnect timeout (D20: SFxT keeps its 10 s).
constexpr int kDisconnectTimeoutMs = 10000;

// A spectator plays the frames the host confirmed as they come, one an update; once it is this far behind (a slow
// start, a hitch) it plays two an update until it has caught up (the game's own Spectate state fast-forwards at 30).
constexpr int kSpectatorCatchUpFrames = 30;
constexpr int SpectatorFramesThisUpdate(int backlog) { return backlog >= kSpectatorCatchUpFrames ? 2 : 1; }

constexpr int GgpoLocalPort(int portBase) { return portBase + kGgpoPortOffset; }
constexpr int RemoteEndpointPort(int portBase, int seat) { return portBase + kRemotePortOffset + seat; }
// Every port I4 gives this instance fits in 16 bits and none is 0.
constexpr bool ValidPortBase(int portBase) { return portBase > 0 && RemoteEndpointPort(portBase, kMaxSeats - 1) <= 0xFFFF; }

enum class SessionRole {
	None,      // no session: the plan is not ready, or it has no place for this machine (see SessionLayout::error)
	Player,    // ggpo_start_session
	Spectator, // ggpo_start_spectating
};

struct LayoutPlayer {
	int playerNum = 0;  // GGPO player_num, 1-based, the plan's order
	int seat = -1;
	uint32_t mask = 0;  // the machine's fighter slots
	bool local = false; // this machine (GGPO_PLAYERTYPE_LOCAL); else REMOTE at 127.0.0.1:port
	int port = 0;       // remote only: B+10+seat
};

struct LayoutSpectator {
	int seat = -1;
	int port = 0; // B+10+seat
};

struct SessionLayout {
	SessionRole role = SessionRole::None;
	std::string error; // role None: why
	int numPlayers = 0;
	int inputBytes = kMachineInputBytes;
	int localPort = 0;                       // B+9
	std::vector<LayoutPlayer> players;       // Player: every machine, player_num order
	std::vector<LayoutSpectator> spectators; // Player on the GGPO host only: who it serves
	int hostSeat = -1;                       // the GGPO host (player 1)
	int hostPort = 0;                        // Spectator: B+10+hostSeat
	uint32_t localMask = 0;                  // this machine's slots (0 on a spectator)
	std::vector<uint32_t> machineMasks;      // player_num order, for UnpackSlotPads

	bool IsHost() const { return role == SessionRole::Player && !players.empty() && players.front().local; }
	// The seat of the GGPO player with this player_num, -1 for none.
	int SeatOfPlayer(int playerNum) const {
		for (const LayoutPlayer& p : players)
			if (p.playerNum == playerNum) return p.seat;
		return -1;
	}
};

namespace detail {
inline SessionLayout NoSession(std::string why) {
	SessionLayout layout;
	layout.error = std::move(why);
	return layout;
}
} // namespace detail

// The session this machine opens for a decided plan.
inline SessionLayout LayoutSession(const BattlePlan& plan, int selfSeat, int portBase) {
	if (plan.state != PlanState::Ready) return detail::NoSession("the battle plan is not ready");
	if (selfSeat < 0 || selfSeat >= kMaxSeats) return detail::NoSession("no seat");
	if (!ValidPortBase(portBase)) return detail::NoSession("port base " + std::to_string(portBase) + " out of range");
	const int machines = static_cast<int>(plan.machines.size());
	// GGPO's p2p backend needs a remote to synchronise with; a battle whose humans are all on one machine has nothing
	// to exchange (the native online flow never makes one).
	if (machines < 2) return detail::NoSession("only one fighting machine");
	if (machines > kMaxMachines) return detail::NoSession(std::to_string(machines) + " fighting machines, GGPO takes 4");
	if (plan.ggpoHostSeat != plan.machines.front().seat) return detail::NoSession("the GGPO host is not player 1");

	SessionLayout layout;
	layout.numPlayers = machines;
	layout.localPort = GgpoLocalPort(portBase);
	layout.hostSeat = plan.ggpoHostSeat;
	layout.machineMasks = plan.MachineMasks();
	bool selfFights = false;
	for (const PlanMachine& m : plan.machines) {
		if (!PackableMask(m.mask)) return detail::NoSession("seat " + std::to_string(m.seat) + " has an unpackable mask");
		LayoutPlayer p;
		p.playerNum = m.playerNum;
		p.seat = m.seat;
		p.mask = m.mask;
		p.local = m.seat == selfSeat;
		if (p.local) {
			selfFights = true;
			layout.localMask = m.mask;
		} else {
			p.port = RemoteEndpointPort(portBase, m.seat);
		}
		layout.players.push_back(p);
	}
	bool selfWatches = false;
	for (int seat : plan.spectators) selfWatches = selfWatches || seat == selfSeat;
	if (selfFights == selfWatches) return detail::NoSession(selfFights ? "this seat both fights and watches" : "this seat is not in the plan");

	if (selfFights) {
		layout.role = SessionRole::Player;
		if (layout.IsHost())
			for (int seat : plan.spectators) layout.spectators.push_back({seat, RemoteEndpointPort(portBase, seat)});
		return layout;
	}
	layout.role = SessionRole::Spectator;
	layout.players.clear(); // a spectator adds no players: it is the host's
	layout.hostPort = RemoteEndpointPort(portBase, plan.ggpoHostSeat);
	return layout;
}

} // namespace sfxt::net
