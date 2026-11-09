#pragma once

#include <ggponet.h>

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "net/DelayChoice.hxx"
#include "net/PadPack.hxx"
#include "net/SessionLayout.hxx"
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
	// The newest frame whose input every fighter has sent (ggpo_get_last_confirmed_frame), -1 before any or with no
	// session.
	int LastConfirmedFrame() const;
	// Player: every live remote fighter's first input has arrived here (net::StartGate's wait). localFrame: GGPO's frame
	// count, the frames this machine has stepped. With two machines that is a confirmed frame. With more, GGPO confirms a
	// frame only once every peer has reported having it (PollNPlayers), which the gated peers do only on GGPO's 200 ms
	// resend, so each remote is read on its own: GGPO's frame advantage toward it is (its last input in + the round
	// trip in frames) - localFrame (UdpProtocol::SetLocalFrameNumber, the pinned fork c88b667; ping and advantage are
	// written in the same poll), so its last input in is local_frames_behind - ping * 60 / 1000 + localFrame, -1 before
	// any. A remote whose stats cannot be read counts as not in.
	bool FirstInputsIn(int localFrame) const;	// Spectator: confirmed frames received and not played yet (0 elsewhere or when unknown).
	int SpectatorBacklog() const;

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
};

} // namespace sfxt
