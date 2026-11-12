#include "NetSession.hxx"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace sfxt {
namespace {

// GGPO's names are char* (its API predates const); the strings are copied before every call.
constexpr char kGameName[] = "sfxt";

std::string Failed(const char* call, GGPOErrorCode code) {
	char text[96];
	std::snprintf(text, sizeof text, "%s failed, code %d", call, static_cast<int>(code));
	return text;
}

} // namespace

GGPOErrorCode NetSession::Open(const net::SessionLayout& layout, GGPOSessionCallbacks& callbacks, const Options& options, std::string* error) {
	Close();
	auto fail = [&](const std::string& why, GGPOErrorCode code) {
		if (error) *error = why;
		Close();
		return code;
	};
	if (layout.role == net::SessionRole::None) return fail("no session: " + layout.error, GGPO_ERRORCODE_INVALID_REQUEST);
	if (layout.numPlayers < 2 || layout.numPlayers > GGPO_MAX_PLAYERS || layout.inputBytes != net::kMachineInputBytes ||
	    static_cast<int>(layout.machineMasks.size()) != layout.numPlayers)
		return fail("layout out of range", GGPO_ERRORCODE_INVALID_REQUEST);
	layout_ = layout;
	char game[sizeof kGameName];
	std::memcpy(game, kGameName, sizeof game);
	char host[32];
	strncpy_s(host, options.host ? options.host : "127.0.0.1", _TRUNCATE);
	const auto port = [](int p) { return static_cast<unsigned short>(p); };

	if (Spectating()) {
		const GGPOErrorCode r = ggpo_start_spectating(&session_, &callbacks, game, layout.numPlayers, layout.inputBytes, port(layout.localPort),
		                                              host, port(layout.hostPort));
		if (!GGPO_SUCCEEDED(r)) {
			session_ = nullptr;
			return fail(Failed("ggpo_start_spectating", r), r);
		}
		// The spectator backend reports the host's loss with handle 0.
		remotes_[0] = {layout.hostSeat, false, false};
	} else {
		GGPOErrorCode r = ggpo_start_session(&session_, &callbacks, game, layout.numPlayers, layout.inputBytes, port(layout.localPort));
		if (!GGPO_SUCCEEDED(r)) {
			session_ = nullptr;
			return fail(Failed("ggpo_start_session", r), r);
		}
		for (const net::LayoutPlayer& p : layout.players) {
			GGPOPlayer player{};
			player.size = sizeof player;
			player.player_num = p.playerNum;
			player.type = p.local ? GGPO_PLAYERTYPE_LOCAL : GGPO_PLAYERTYPE_REMOTE;
			if (!p.local) {
				strcpy_s(player.u.remote.ip_address, host);
				player.u.remote.port = port(p.port);
			}
			GGPOPlayerHandle handle = GGPO_INVALID_HANDLE;
			if (!GGPO_SUCCEEDED(r = ggpo_add_player(session_, &player, &handle))) return fail(Failed("ggpo_add_player", r), r);
			if (p.local) local_ = handle;
			else remotes_[handle] = {p.seat, false, false};
		}
		// Spectators only before the session synchronises (GGPO takes them only then), so right here.
		std::vector<int> spectatorHandles;
		int extra = static_cast<int>(layout.players.size());
		for (const net::LayoutSpectator& s : layout.spectators) {
			GGPOPlayer player{};
			player.size = sizeof player;
			player.player_num = ++extra;
			player.type = GGPO_PLAYERTYPE_SPECTATOR;
			strcpy_s(player.u.remote.ip_address, host);
			player.u.remote.port = port(s.port);
			GGPOPlayerHandle handle = GGPO_INVALID_HANDLE;
			if (!GGPO_SUCCEEDED(r = ggpo_add_player(session_, &player, &handle))) return fail(Failed("ggpo_add_player (spectator)", r), r);
			remotes_[handle] = {s.seat, true, false};
			spectatorHandles.push_back(handle);
		}
		spectatorPolicy_.Start(GetTickCount64(), spectatorHandles, sf4e::SpectatorPolicy::SyncDeadlineMs);
		if (local_ == GGPO_INVALID_HANDLE) return fail("the layout has no local player", GGPO_ERRORCODE_INVALID_REQUEST);
		const int delay = (std::max)(options.delay, 0);
		if (!GGPO_SUCCEEDED(r = ggpo_set_frame_delay(session_, local_, delay))) return fail(Failed("ggpo_set_frame_delay", r), r);
	}
	disconnectTimeoutMs_ = options.disconnectTimeoutMs;
	// The spectator backend keeps no timeout of its own (HostSilence stands in for it).
	if (!Spectating()) {
		const GGPOErrorCode r = ggpo_set_disconnect_timeout(session_, options.disconnectTimeoutMs);
		if (!GGPO_SUCCEEDED(r)) return fail(Failed("ggpo_set_disconnect_timeout", r), r);
	}
	return GGPO_OK;
}

void NetSession::Close() {
	if (session_) ggpo_close_session(session_);
	session_ = nullptr;
	layout_ = {};
	local_ = GGPO_INVALID_HANDLE;
	remotes_.clear();
	spectatorPolicy_ = {};
	disconnectTimeoutMs_ = 0;
	played_ = silenceReported_ = false;
	playedAtMs_ = 0;
}

GGPOErrorCode NetSession::AddLocalInput(const net::SlotPads& pads, uint32_t* packed) {
	if (!session_ || Spectating()) return GGPO_ERRORCODE_INVALID_REQUEST;
	uint32_t input = net::PackMachineInput(layout_.localMask, pads);
	if (packed) *packed = input;
	return ggpo_add_local_input(session_, local_, &input, sizeof input);
}

GGPOErrorCode NetSession::SynchronizeInput(net::SlotPads& pads, int* disconnectFlags) {
	if (!session_) return GGPO_ERRORCODE_INVALID_REQUEST;
	uint32_t inputs[GGPO_MAX_PLAYERS]{};
	int flags = 0;
	const GGPOErrorCode r = ggpo_synchronize_input(session_, inputs, layout_.numPlayers * layout_.inputBytes, &flags);
	if (disconnectFlags) *disconnectFlags = flags;
	if (!GGPO_SUCCEEDED(r)) return r;
	pads = net::UnpackSlotPads(layout_.machineMasks.data(), inputs, layout_.machineMasks.size());
	if (Spectating()) {
		played_ = true;
		playedAtMs_ = GetTickCount();
	}
	return r;
}

std::optional<NetSession::Lost> NetSession::HostSilence(uint32_t nowMs) {
	if (!session_ || !Spectating() || !played_ || silenceReported_ || disconnectTimeoutMs_ <= 0) return std::nullopt;
	if (nowMs - playedAtMs_ <= HostSilenceMs()) return std::nullopt;
	silenceReported_ = true;
	return OnDisconnected(0); // the spectator backend's handle for its host
}

std::vector<int> NetSession::LiveRemoteHandles() const {
	std::vector<int> handles;
	if (Spectating()) return handles;
	for (const auto& [handle, remote] : remotes_)
		if (!remote.spectator && !remote.lost) handles.push_back(handle);
	return handles;
}

std::vector<net::RiftSample> NetSession::RiftSamples() const {
	std::vector<net::RiftSample> samples;
	for (int handle : LiveRemoteHandles()) {
		GGPONetworkStats stats{};
		if (GGPO_SUCCEEDED(ggpo_get_network_stats(session_, handle, &stats)))
			samples.push_back({handle, static_cast<double>(stats.timesync.local_frames_behind), static_cast<double>(stats.timesync.remote_frames_behind)});
	}
	return samples;
}

int NetSession::WorstPingMs() const {
	int worst = -1;
	for (int handle : LiveRemoteHandles()) {
		GGPONetworkStats stats{};
		if (GGPO_SUCCEEDED(ggpo_get_network_stats(session_, handle, &stats)) && stats.network.ping > 0) worst = (std::max)(worst, stats.network.ping);
	}
	return worst;
}

bool NetSession::FirstInputsIn(int localFrame) const {
	if (!session_ || Spectating()) return false;
	for (int handle : LiveRemoteHandles()) {
		GGPONetworkStats stats{};
		if (!GGPO_SUCCEEDED(ggpo_get_network_stats(session_, handle, &stats))) return false;
		if (stats.timesync.local_frames_behind - stats.network.ping * 60 / 1000 + localFrame < 0) return false;
	}
	return true;
}

bool NetSession::StartGateHolds(net::StartGate& gate, uint32_t nowMs, int fallbackPingMs) const {
	if (Spectating() || !gate.Stepped() || gate.Open()) return false;
	const int ping = WorstPingMs();
	return !gate.MayStep(nowMs, FirstInputsIn(1), ping > 0 ? ping : fallbackPingMs);
}

int NetSession::SpectatorBacklog() const {
	int frames = 0;
	if (!session_ || !Spectating() || !GGPO_SUCCEEDED(ggpo_get_spectator_backlog(session_, &frames))) return 0;
	return (std::max)(frames, 0);
}

std::vector<int> NetSession::LinkedSeats() const {
	std::vector<int> seats;
	for (const auto& [handle, remote] : remotes_) seats.push_back(remote.seat);
	return seats;
}

int NetSession::SeatOf(GGPOPlayerHandle handle) const {
	const auto it = remotes_.find(handle);
	return it == remotes_.end() ? -1 : it->second.seat;
}

NetSession::Lost NetSession::OnDisconnected(GGPOPlayerHandle handle) {
	Lost lost;
	const auto it = remotes_.find(handle);
	if (it == remotes_.end()) return lost;
	it->second.lost = true;
	spectatorPolicy_.OnDisconnected(handle);
	lost.seat = it->second.seat;
	lost.spectator = it->second.spectator;
	lost.fighter = !it->second.spectator;
	return lost;
}

void NetSession::OnEvent(const GGPOEvent& event, uint64_t nowMs) {
	if (!session_ || Spectating()) return;
	if (event.code == GGPO_EVENTCODE_SYNCHRONIZED_WITH_PEER) {
		const auto it = remotes_.find(event.u.synchronized.player);
		if (it == remotes_.end()) return;
		if (it->second.spectator) spectatorPolicy_.OnSynchronized(event.u.synchronized.player);
		else spectatorPolicy_.OnFighterSynchronized(nowMs);
	} else if (event.code == GGPO_EVENTCODE_RUNNING) {
		spectatorPolicy_.OnRunning(nowMs);
	}
}

std::vector<int> NetSession::DropSlowSpectators(uint64_t nowMs) {
	std::vector<int> seats;
	if (!session_ || Spectating()) return seats;
	std::vector<int> drop = spectatorPolicy_.SyncOverdue(nowMs);
	if (spectatorPolicy_.SampleDue(nowMs)) {
		for (int handle : spectatorPolicy_.Handles()) {
			GGPONetworkStats stats{};
			if (GGPO_SUCCEEDED(ggpo_get_network_stats(session_, handle, &stats)) &&
			    spectatorPolicy_.Sample(handle, stats.network.send_queue_len, stats.network.ping))
				drop.push_back(handle);
		}
	}
	for (int handle : drop) {
		ggpo_disconnect_player(session_, handle);
		const auto it = remotes_.find(handle);
		if (it != remotes_.end()) seats.push_back(it->second.seat);
	}
	return seats;
}

} // namespace sfxt
