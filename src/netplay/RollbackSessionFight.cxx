// RollbackSession: the roles that play through GGPO's predicting backends (RollbackSession.hxx, "Seats and roles"). A
// fighter plays GGPO's peer backend against the other fighters (one in a 1v1, three at a table of pairs:
// docs/design/EMBER_2V2.md section 3), and P1 serves the room's watchers beside it; the synctest plays GGPO's
// own synctest backend with both players local. Both add this machine's input, take every playing machine's input back
// (predicted where another's has not come), and let GGPO's advance save the frame and roll back.

#include "RollbackSession.hxx"
#include "PadButtons.hxx"

#include "GgpoDisconnectTolerance.hxx"
#include "StallPresses.hxx"
#include "WatcherStreams.hxx"
#include "sf4e__RollbackDiagnostics.hxx"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace sfxt::netplay {

namespace diag = sf4e::diag;

namespace {

constexpr char kGameName[] = "sfxt-ember";

} // namespace

// What a fighter and the synctest share: GGPO's players, and a live frame through GGPO's predicting backend.
class RollbackSession::GgpoPlayRole : public RollbackSession::Role {
public:
	using Role::Role;

	std::optional<RollbackSession::StepResult> Begin(const SfxtInput& local) override
	{
		GGPOErrorCode result;
		{
			diag::ScopedTimer timer(diag::OP_ADD_LOCAL_INPUT);
			SfxtInput input = local; // GGPO's API takes a mutable pointer
			result = ggpo_add_local_input(Ggpo(), handles_[LocalPlayer()], &input, static_cast<int>(sizeof(input)));
		}
		if (const auto refused = Refusal(result, "add_local_input", diag::CALL_ADD_LOCAL_INPUT)) return refused;
		Gate().OnFrameAccepted();
		return std::nullopt;
	}
	std::optional<RollbackSession::StepResult> Play() override
	{
		FrameInputs synced;
		GGPOErrorCode result;
		{
			diag::ScopedTimer timer(diag::OP_SYNC_INPUT);
			result = s_.Synchronize(synced);
		}
		if (const auto refused = Refusal(result, "synchronize_input", diag::CALL_SYNC_INPUT)) return refused;
		s_.PlayFrame(synced, FramePass::Live);
		return std::nullopt;
	}
	void TellInputsIgnored(bool ignored) override
	{
		// GGPO's synctest backend has no ignored inputs: its answer is not an error
		// worth a word, and BattleInputs keeps the frame alike either way.
		ggpo_set_inputs_ignored(Ggpo(), ignored);
	}
	std::optional<RollbackSession::StepResult> End(int) override
	{
		GGPOErrorCode result;
		{
			diag::ScopedTimer timer(diag::OP_ADVANCE_FRAME_API);
			result = ggpo_advance_frame(Ggpo()); // saves the frame, and may roll back
		}
		if (const auto refused = Refusal(result, "advance_frame", diag::CALL_ADVANCE_FRAME)) return refused;
		if (diag::Enabled()) diag::G().OnFrameAdvanced(diag::NowMs());
		return std::nullopt;
	}

protected:
	// This machine's GGPO player, whose input Begin adds.
	virtual int LocalPlayer() const = 0;
	GGPOSession* Ggpo() const { return s_.session_; }
	sf4e::gate::GgpoGateModel& Gate() const { return s_.run_.gate; }
	const LogSink& Log() const { return s_.config_.log; }
	std::optional<RollbackSession::StepResult> Refusal(GGPOErrorCode result, const char* call, int site) const
	{
		return s_.Refusal(result, call, site);
	}
	// The frame, once the gate lets it run.
	RollbackSession::StepResult Advance(const SfxtInput& local) const
	{
		if (!Gate().CanAdvanceDeterministicFrame()) return RollbackSession::StepResult::Waiting;
		if (const auto stopped = s_.AdvanceLive(local)) return *stopped;
		return RollbackSession::StepResult::Advanced;
	}
	// Adds GGPO's player `p` (0: P1), local or reached at `remote`.
	const char* AddPlayer(int p, bool local, const Endpoint& remote)
	{
		GGPOPlayer player{};
		player.size = sizeof(player);
		player.player_num = p + 1;
		player.type = local ? GGPO_PLAYERTYPE_LOCAL : GGPO_PLAYERTYPE_REMOTE;
		if (!local) {
			std::snprintf(player.u.remote.ip_address, sizeof(player.u.remote.ip_address), "%s", remote.host.c_str());
			player.u.remote.port = remote.port;
		}
		return ggpo_add_player(Ggpo(), &player, &handles_[static_cast<std::size_t>(p)]) == GGPO_OK ? nullptr : "ggpo_add_player failed";
	}

	std::array<GGPOPlayerHandle, kMaxMachines> handles_{};
};

class RollbackSession::FighterRole final : public GgpoPlayRole {
public:
	FighterRole(RollbackSession& session, const FighterSeat& seat) : GgpoPlayRole(session), seat_(seat) {}

	// Only a refused local submission can lose a tap. A prompt waiting for
	// confirmed inputs already submitted its frame; it never comes here twice.
	std::optional<StepResult> Begin(const SfxtInput& local) override
	{
		if (s_.game_.InputsIgnored()) {
			presses_.Reset();
			return GgpoPlayRole::Begin(local);
		}
		const std::uint32_t sampled = local.pad[0];
		const std::uint32_t sent = presses_.Send(sampled);
		SfxtInput input = local;
		input.pad[0] = static_cast<std::uint16_t>(sent);
		const auto stopped = GgpoPlayRole::Begin(input);
		if (!stopped) presses_.Accepted(sampled, sent);
		else if (*stopped == StepResult::PredictionStall) presses_.Refused(sampled);
		else presses_.Reset();
		return stopped;
	}

	const char* Open(GGPOSessionCallbacks& callbacks) override
	{
		if (ggpo_start_session(&s_.session_, &callbacks, kGameName, seat_.machines, sizeof(SfxtInput), seat_.localPort) != GGPO_OK ||
			!s_.session_) {
			s_.session_ = nullptr;
			return "ggpo_start_session failed (is the local port free?)";
		}
		// Before the players: GGPO gives each link the settings current when it is added.
		sf4e::GgpoDisconnectTolerance::Apply(Ggpo());
		for (int p = 0; p < seat_.machines; ++p) {
			if (const char* refused = AddPlayer(p, p == seat_.player, seat_.peers[static_cast<std::size_t>(p)])) return refused;
		}
		// Only P1 streams to the watchers, after every fighter.
		if (seat_.player == 0) watchers_.Add(Ggpo(), seat_.watchers, seat_.watcherSyncDeadlineMs, NowMs(), Log());
		const GGPOErrorCode delayed = ggpo_set_frame_delay(Ggpo(), handles_[static_cast<std::size_t>(seat_.player)], seat_.inputDelay);
		appliedDelay_ = GGPO_SUCCEEDED(delayed) ? seat_.inputDelay : -1;
		return nullptr;
	}
	void Started() override
	{
		std::string peers;
		for (int p = 0; p < seat_.machines; ++p) {
			if (p == seat_.player) continue;
			const Endpoint& peer = seat_.peers[static_cast<std::size_t>(p)];
			peers += (peers.empty() ? "" : ", ") + PlayerLabel(p) + " " + peer.host + ":" + std::to_string(peer.port);
		}
		Logf(Log(), "session: started as %s (player %d of %d), port %u -> %s, delay %d (%s), tolerance %d/%d ms, %zu watcher(s)",
			Label(Seat{seat_}).c_str(), seat_.player + 1, seat_.machines, seat_.localPort, peers.c_str(), seat_.inputDelay,
			appliedDelay_ < 0 ? "refused" : "taken", sf4e::GgpoDisconnectTolerance::TimeoutMs, sf4e::GgpoDisconnectTolerance::NotifyMs,
			watchers_.Count());
	}
	StepResult Step(const SfxtInput& local) override
	{
		// Inputs that arrived since the frame end's poll are used on this frame,
		// not the next (SF4 v0.8.7).
		if (!s_.Idle(diag::OP_GGPO_IDLE_PRE_SIM)) return StepResult::Failed;
		const auto now = NowMs();
		watchers_.Poll(Ggpo(), now, Log());
		const auto step = Advance(local);
		if (seat_.machines <= kMinMachines || step == StepResult::Failed) return step;
		// A working transport can keep sending acknowledgements while one
		// mesh input never advances. Give it the same grace as a silent link.
		if (step != StepResult::PredictionStall || Gate().connectionWarningActive) stalledSince_.reset();
		else if (!stalledSince_) stalledSince_ = now;
		else if (now - *stalledSince_ >= sf4e::GgpoDisconnectTolerance::TimeoutMs) {
			s_.Fail(Failure::PeerLeft, "no input progress at frame " + std::to_string(s_.Frame()) +
				" (confirmed through " + std::to_string(LastConfirmed()) + ")");
			return StepResult::Failed;
		}
		return step;
	}
	void Poll() override
	{
		if (s_.Idle(diag::OP_GGPO_IDLE)) watchers_.Poll(Ggpo(), NowMs(), Log());
	}
	bool TakeEvent(const GGPOEvent& info) override
	{
		switch (info.code) {
		case GGPO_EVENTCODE_SYNCHRONIZED_WITH_PEER:
			return watchers_.OnSynchronized(info.u.synchronized.player, NowMs(), Log());
		case GGPO_EVENTCODE_RUNNING:
			watchers_.OnRunning(NowMs());
			return false;
		case GGPO_EVENTCODE_DISCONNECTED_FROM_PEER:
			Disconnected(info.u.disconnected.player);
			return true;
		case GGPO_EVENTCODE_CONNECTION_INTERRUPTED:
			// A watcher's link is not the fight's; draining, the fighters' are no longer either.
			if (watchers_.Owns(info.u.connection_interrupted.player) || s_.Draining()) return true;
			return Interrupted(info.u.connection_interrupted.player, info.u.connection_interrupted.disconnect_timeout);
		case GGPO_EVENTCODE_CONNECTION_RESUMED:
			if (watchers_.Owns(info.u.connection_resumed.player)) return true;
			return Resumed(info.u.connection_resumed.player);
		default:
			return false;
		}
	}
	int LastConfirmed() const override
	{
		int frame = -1;
		return ggpo_get_last_confirmed_frame(Ggpo(), &frame) == GGPO_OK ? frame : -1;
	}
	bool InputsIn(int frame) const override { return LastConfirmed() >= frame; }
	// With more than one other machine, the mean of their views (a full mesh paced towards its mean converges on one
	// clock; EMBER_2V2.md section 3.1) and the longest round trip.
	std::optional<Rift> ReadRift() const override
	{
		Rift mean{0.0, 0.0, -1};
		int read = 0;
		for (int p = 0; p < seat_.machines; ++p) {
			GGPONetworkStats stats{};
			if (p == seat_.player || ggpo_get_network_stats(Ggpo(), handles_[static_cast<std::size_t>(p)], &stats) != GGPO_OK) continue;
			mean.localFramesBehind += stats.timesync.local_frames_behind;
			mean.remoteFramesBehind += stats.timesync.remote_frames_behind;
			mean.pingMs = (std::max)(mean.pingMs, stats.network.ping);
			mean.pingByPlayer[static_cast<std::size_t>(p)] = stats.network.ping;
			++read;
		}
		if (!read) return std::nullopt;
		mean.localFramesBehind /= read;
		mean.remoteFramesBehind /= read;
		return mean;
	}
	std::array<bool, kMaxMachines> Interrupted() const override
	{
		std::array<bool, kMaxMachines> interrupted{};
		for (std::size_t p = 0; p < kMaxMachines; ++p) interrupted[p] = open_[p].has_value();
		return interrupted;
	}
	int AppliedDelay() const override { return appliedDelay_; }
	std::size_t ServedWatchers() const override { return watchers_.Count(); }
	std::vector<std::size_t> TakeDroppedWatchers() override { return watchers_.TakeDropped(); }

private:
	int LocalPlayer() const override { return seat_.player; }

	// The GGPO player of a fighter's handle, or -1 for none of the fight's (a watcher's).
	int PlayerOf(GGPOPlayerHandle handle) const
	{
		for (int p = 0; p < seat_.machines; ++p)
			if (handles_[static_cast<std::size_t>(p)] == handle) return p;
		return -1;
	}
	// With more than one other fighter the fight's link is interrupted while any of them is: the session's common
	// handling (the gate) hears only the first interruption and the last resumption; true swallows the rest. Each
	// fighter's interruption is kept, and the countdown (LinkState) runs to the one GGPO drops first of those still open.
	bool Interrupted(GGPOPlayerHandle handle, int disconnectTimeoutMs)
	{
		const bool first = std::none_of(open_.begin(), open_.end(), [](const auto& open) { return open.has_value(); });
		if (const int p = PlayerOf(handle); p >= 0)
			open_[static_cast<std::size_t>(p)] = OpenInterruption{static_cast<std::uint32_t>(NowMs()), disconnectTimeoutMs};
		if (first) return false;
		CountToFirstDrop();
		return true;
	}
	bool Resumed(GGPOPlayerHandle handle)
	{
		if (const int p = PlayerOf(handle); p >= 0) open_[static_cast<std::size_t>(p)].reset();
		if (std::none_of(open_.begin(), open_.end(), [](const auto& open) { return open.has_value(); })) return false;
		CountToFirstDrop();
		return true;
	}
	// The countdown's start and length are the open interruption's that GGPO drops first.
	void CountToFirstDrop()
	{
		const std::uint32_t now = static_cast<std::uint32_t>(NowMs());
		const OpenInterruption* first = nullptr;
		std::int64_t firstLeft = 0;
		for (const std::optional<OpenInterruption>& open : open_) {
			if (!open) continue;
			const std::int64_t left = static_cast<std::int64_t>(open->timeoutMs) - static_cast<std::int64_t>(now - open->sinceMs);
			if (!first || left < firstLeft) {
				first = &*open;
				firstLeft = left;
			}
		}
		s_.run_.gate.connectionWarningStartedAtMs = first->sinceMs;
		s_.run_.disconnectTimeoutMs = first->timeoutMs;
	}

	void Disconnected(GGPOPlayerHandle handle)
	{
		// A watcher's link is not the fight's; draining, a fighter leaving is expected.
		if (watchers_.OnDisconnected(handle, Log())) return;
		const std::string who = PlayerLabel(PlayerOf(handle));
		if (s_.Draining()) {
			Logf(Log(), "session: %s left; the session stays for the watchers", who.c_str());
			return;
		}
		s_.run_.disconnectTimeoutMs = 0;
		// Any fighter dropped ends the session: a table of pairs plays on for nobody (EMBER_2V2.md section 2.4).
		// GGPO's send-errors patch: a send that failed for good disconnects the
		// endpoint that sent, so that fighter may never have left.
		int sendError = 0;
		if (ggpo_get_send_error(Ggpo(), handle, &sendError) == GGPO_OK && sendError) {
			s_.Fail(Failure::CannotSend, "this machine could not send to " + who + " (Winsock error " + std::to_string(sendError) + ")");
		} else {
			s_.Fail(Failure::PeerLeft, who + "'s machine stopped answering");
		}
	}

	const FighterSeat seat_;
	std::optional<std::uint64_t> stalledSince_;
	using Presses = sf4e::StallPressesFor<kAttackButtons>;
	Presses presses_;
	WatcherStreams watchers_; // P1's
	int appliedDelay_ = -1;
	// A fighter's link interrupted and not resumed: since when, and GGPO's time until it drops it.
	struct OpenInterruption {
		std::uint32_t sinceMs = 0;
		int timeoutMs = 0;
	};
	std::array<std::optional<OpenInterruption>, kMaxMachines> open_{}; // by GGPO player
};

class RollbackSession::SyncTestRole final : public GgpoPlayRole {
public:
	SyncTestRole(RollbackSession& session, const SyncTestSeat& seat) : GgpoPlayRole(session), seat_(seat) {}

	const char* Open(GGPOSessionCallbacks& callbacks) override
	{
		char name[sizeof(kGameName)];
		std::snprintf(name, sizeof(name), "%s", kGameName); // the synctest's API takes a mutable name
		// Two machines: the backend keeps every player's input in one GameInput.
		if (ggpo_start_synctest(&s_.session_, &callbacks, name, kMinMachines, sizeof(SfxtInput), seat_.distance) != GGPO_OK ||
			!s_.session_) {
			s_.session_ = nullptr;
			return "ggpo_start_synctest failed";
		}
		for (int p = 0; p < kMinMachines; ++p) {
			if (const char* refused = AddPlayer(p, true, {})) return refused;
		}
		return nullptr;
	}
	void Started() override { Logf(Log(), "session: GGPO synctest, %d frame(s) back", seat_.distance); }
	StepResult Step(const SfxtInput& local) override
	{
		if (!s_.Idle(diag::OP_GGPO_IDLE_PRE_SIM)) return StepResult::Failed;
		return Advance(local);
	}
	void Poll() override { s_.Idle(diag::OP_GGPO_IDLE); }
	// The synctest replays its frames every step: none is ever final.
	int LastConfirmed() const override { return -1; }
	// GGPO's synctest compares the saves' Local hashes itself.
	void Saved(int slot, int, int* checksum) override { *checksum = static_cast<int>(s_.game_.HashSlot(slot, HashScope::Local)); }
	int AppliedDelay() const override { return 0; }

private:
	int LocalPlayer() const override { return 0; } // GGPO's synctest takes P1's input; P2's is its own
	const SyncTestSeat seat_;
};

std::unique_ptr<RollbackSession::Role> RollbackSession::FighterFor(RollbackSession& session, const FighterSeat& seat)
{
	return std::make_unique<FighterRole>(session, seat);
}

std::unique_ptr<RollbackSession::Role> RollbackSession::SyncTestFor(RollbackSession& session, const SyncTestSeat& seat)
{
	return std::make_unique<SyncTestRole>(session, seat);
}

} // namespace sfxt::netplay
