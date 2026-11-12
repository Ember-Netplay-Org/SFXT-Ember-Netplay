#pragma once

#include <ggponet.h>

#include <map>
#include <optional>
#include <string>
#include <vector>

// windows.h's min/max macros break the header's std::max.
#pragma push_macro("min")
#pragma push_macro("max")
#undef min
#undef max
#include <common/SpectatorPolicy.hxx>
#pragma pop_macro("max")
#pragma pop_macro("min")

#include "net/DelayChoice.hxx"
#include "net/PadPack.hxx"
#include "net/SessionLayout.hxx"
#include "net/StartGate.hxx"
#include "net/WorstRift.hxx"

// The GGPO session of one online battle (BUILD_PLAN §3 SC2), opened from its SessionLayout: a fighting machine starts
// a session of N machines with one LOCAL player, a REMOTE per other machine at its I4 endpoint and, on the GGPO host,
// the spectators; a spectator starts spectating the host. Inputs go in and out as slot pads, packed per machine (D3).
// GGPO's callbacks carry no context, so the caller passes its own (the sidecar's GgpoSave/Load/Advance, or a test's)
// and routes them. No game code here: the sidecar and the in-process GGPO tests (SfxtNetSession*) run the same class.
namespace sfxt {

class NetSession {
public:
	struct Options {
		int delay = net::kAutoDelayMin; // this machine's input delay (players only)
		int disconnectTimeoutMs = net::kDisconnectTimeoutMs;
		const char* host = "127.0.0.1"; // where the I4 endpoints are (always loopback: the bridge or hub binds them)
	};

	// A member GGPO lost (a DISCONNECTED_FROM_PEER event).
	struct Lost {
		int seat = -1;
		bool fighter = false;   // a fighting machine, or (on a spectator) the host it watched: the battle cannot go on
		bool spectator = false; // a spectator the host served: the battle goes on
	};

	NetSession() = default;
	~NetSession() { Close(); }
	NetSession(const NetSession&) = delete;
	NetSession& operator=(const NetSession&) = delete;

	// Opens the layout's session. On failure nothing stays open and `error` says which call failed.
	GGPOErrorCode Open(const net::SessionLayout& layout, GGPOSessionCallbacks& callbacks, const Options& options, std::string* error = nullptr);
	void Close();

	bool IsOpen() const { return session_ != nullptr; }
	GGPOSession* Session() const { return session_; }
	const net::SessionLayout& Layout() const { return layout_; }
	bool Spectating() const { return layout_.role == net::SessionRole::Spectator; }

	// Player: this machine's input for its next frame, from every slot's pad (only its own slots are sent, 16 bits each).
	GGPOErrorCode AddLocalInput(const net::SlotPads& pads, uint32_t* packed = nullptr);
	// Every slot's pad for the frame GGPO runs now (UnpackSlotPads over the plan's machines; slots no machine owns read
	// 0), and GGPO's disconnect flags (bit player_num - 1).
	GGPOErrorCode SynchronizeInput(net::SlotPads& pads, int* disconnectFlags = nullptr);

	// The remote fighter handles not lost yet (spectators are not paced on, and a spectator session has none).
	std::vector<int> LiveRemoteHandles() const;
	// This tick's time-sync pairs over those handles, for the pacer (WorstRiftTracker).
	std::vector<net::RiftSample> RiftSamples() const;
	// The largest round trip GGPO measured to a live remote fighter, -1 when none is known.
	int WorstPingMs() const;
	// Player: every live remote fighter's first input has arrived here (net::StartGate's wait). localFrame: GGPO's frame
	// count, the frames this machine has stepped. Per remote, its last input in is
	// local_frames_behind - ping * 60 / 1000 + localFrame (-1 before any), inverting UdpProtocol::SetLocalFrameNumber
	// (the pinned fork c88b667; the ping and the advantage are both written within one DoPoll). A remote whose stats
	// cannot be read counts as not in.
	bool FirstInputsIn(int localFrame) const;
	// The sidecar's start-gate step (NetplayFrame), one call for it and the GGPO test: true while `gate` holds this
	// player's second frame. Off a player session, before the first frame or once open: false. Else the gate decides
	// from FirstInputsIn(1) (GGPO's frame count is exactly 1 while gated) and the worst round trip, `fallbackPingMs`
	// (the bridge's) while GGPO has none.
	bool StartGateHolds(net::StartGate& gate, uint32_t nowMs, int fallbackPingMs) const;
	// Spectator: confirmed frames received and not played yet (0 elsewhere or when unknown).
	int SpectatorBacklog() const;

	// The seats this session's GGPO talks to directly: a player's remote fighters and (on the GGPO host) its spectators,
	// a spectator's host. Lost ones too. The sidecar links these for the teardown only on a player: GGPO's spectator
	// backend never raises connection interrupted for its host, so a spectator keeps the grace from its stop.
	std::vector<int> LinkedSeats() const;
	// The seat of a remote handle (an event's player), -1 when it is none of this session's.
	int SeatOf(GGPOPlayerHandle handle) const;

	// GGPO host: feeds the spectator policy (Ember's SpectatorPolicy) with a session event: which handles have synchronized,
	// and that the session runs. Call it from the event callback; it only notes.
	void OnEvent(const GGPOEvent& event, uint64_t nowMs);
	// GGPO host: the spectators to let go now (one that has not synchronized in time after the fighters did, or whose
	// unacknowledged backlog keeps growing), disconnected here. Returns their seats. Call it from the frame loop, never
	// from a GGPO callback; the DISCONNECTED_FROM_PEER event then follows as for any lost spectator. A slow watcher must
	// never hold the fighters: GGPO withholds RUNNING until every spectator has synchronized and gives up only at 63
	// frames queued.
	std::vector<int> DropSlowSpectators(uint64_t nowMs);

	// Which member a DISCONNECTED_FROM_PEER event's handle is. A fighter's handle is marked lost (no longer live).
	Lost OnDisconnected(GGPOPlayerHandle handle);
	// Spectator: GGPO's spectator backend has no disconnect timeout (ggpo_set_disconnect_timeout is unsupported there),
	// so a host that went silent is noticed here: once frames have played, no new one for twice the session's timeout
	// means the host is lost (twice: a host held by its own fighters for up to one timeout sends no frames either).
	// Reported once, as the host's Lost; nothing on a player session. nowMs: GetTickCount.
	std::optional<Lost> HostSilence(uint32_t nowMs);
	uint32_t HostSilenceMs() const { return 2u * static_cast<uint32_t>(disconnectTimeoutMs_ > 0 ? disconnectTimeoutMs_ : 0); }

private:
	struct Remote {
		int seat = -1;
		bool spectator = false;
		bool lost = false;
	};

	GGPOSession* session_ = nullptr;
	net::SessionLayout layout_;
	GGPOPlayerHandle local_ = GGPO_INVALID_HANDLE;
	std::map<GGPOPlayerHandle, Remote> remotes_;
	int disconnectTimeoutMs_ = 0;
	bool played_ = false;       // a spectator has played a frame
	uint32_t playedAtMs_ = 0;   // GetTickCount of its newest one
	bool silenceReported_ = false;
	sf4e::SpectatorPolicy spectatorPolicy_; // GGPO host only

};

} // namespace sfxt
