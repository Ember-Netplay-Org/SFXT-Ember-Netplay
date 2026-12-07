// RollbackSession: the roles that play through GGPO's predicting backends (RollbackSession.hxx, "Seats and roles"). A
// fighter plays GGPO's peer backend against the other fighter, and P1 serves the room's watchers beside it; the synctest
// plays GGPO's own synctest backend with both players local. Both add this machine's input, take both machines' inputs
// back (predicted where the other's has not come), and let GGPO's advance save the frame and roll back.

#include "RollbackSession.hxx"

#include "GgpoDisconnectTolerance.hxx"
#include "WatcherStreams.hxx"
#include "sf4e__RollbackDiagnostics.hxx"

#include <array>
#include <cstdio>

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
		int disconnectFlags = 0;
		GGPOErrorCode result;
		{
			diag::ScopedTimer timer(diag::OP_SYNC_INPUT);
			result = ggpo_synchronize_input(Ggpo(), synced.machine.data(), static_cast<int>(sizeof(synced.machine)), &disconnectFlags);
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

	const char* Open(GGPOSessionCallbacks& callbacks) override
	{
		if (ggpo_start_session(&s_.session_, &callbacks, kGameName, kMaxMachines, sizeof(SfxtInput), seat_.link.localPort) !=
				GGPO_OK ||
			!s_.session_) {
			s_.session_ = nullptr;
			return "ggpo_start_session failed (is the local port free?)";
		}
		// Before the players: GGPO gives each link the settings current when it is added.
		sf4e::GgpoDisconnectTolerance::Apply(Ggpo());
		for (int p = 0; p < kMaxMachines; ++p) {
			if (const char* refused = AddPlayer(p, p == seat_.side, seat_.link.remote)) return refused;
		}
		// Only P1 streams to the watchers, after both fighters.
		if (seat_.side == 0) watchers_.Add(Ggpo(), seat_.watchers, seat_.watcherSyncDeadlineMs, NowMs(), Log());
		const GGPOErrorCode delayed = ggpo_set_frame_delay(Ggpo(), handles_[static_cast<std::size_t>(seat_.side)], seat_.inputDelay);
		appliedDelay_ = GGPO_SUCCEEDED(delayed) ? seat_.inputDelay : -1;
		return nullptr;
	}
	void Started() override
	{
		Logf(Log(), "session: started as P%d, port %u -> %s:%u, delay %d (%s), tolerance %d/%d ms, %zu watcher(s)", seat_.side + 1,
			seat_.link.localPort, seat_.link.remote.host.c_str(), seat_.link.remote.port, seat_.inputDelay,
			appliedDelay_ < 0 ? "refused" : "taken", sf4e::GgpoDisconnectTolerance::TimeoutMs, sf4e::GgpoDisconnectTolerance::NotifyMs,
			watchers_.Count());
	}
	StepResult Step(const SfxtInput& local) override
	{
		// Inputs that arrived since the frame end's poll are used on this frame,
		// not the next (SF4 v0.8.7).
		if (!s_.Idle(diag::OP_GGPO_IDLE_PRE_SIM)) return StepResult::Failed;
		watchers_.Poll(Ggpo(), NowMs(), Log());
		return Advance(local);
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
			// A watcher's link is not the fight's; draining, the other fighter's is no longer either.
			return watchers_.Owns(info.u.connection_interrupted.player) || s_.Draining();
		case GGPO_EVENTCODE_CONNECTION_RESUMED:
			return watchers_.Owns(info.u.connection_resumed.player);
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
	std::optional<Rift> ReadRift() const override
	{
		GGPONetworkStats stats{};
		if (ggpo_get_network_stats(Ggpo(), handles_[static_cast<std::size_t>(1 - seat_.side)], &stats) != GGPO_OK) return std::nullopt;
		return Rift{static_cast<double>(stats.timesync.local_frames_behind), static_cast<double>(stats.timesync.remote_frames_behind),
			stats.network.ping};
	}
	int AppliedDelay() const override { return appliedDelay_; }
	std::size_t ServedWatchers() const override { return watchers_.Count(); }
	std::vector<std::size_t> TakeDroppedWatchers() override { return watchers_.TakeDropped(); }

private:
	int LocalPlayer() const override { return seat_.side; }

	void Disconnected(GGPOPlayerHandle handle)
	{
		// A watcher's link is not the fight's; draining, the other fighter leaving is expected.
		if (watchers_.OnDisconnected(handle, Log())) return;
		if (s_.Draining()) {
			Logf(Log(), "session: the other fighter left; the session stays for the watchers");
			return;
		}
		s_.run_.disconnectTimeoutMs = 0;
		// GGPO's send-errors patch: a send that failed for good disconnects the
		// endpoint that sent, so the other machine may never have left.
		int sendError = 0;
		if (ggpo_get_send_error(Ggpo(), handle, &sendError) == GGPO_OK && sendError) {
			s_.Fail(Failure::CannotSend, "this machine could not send to the other (Winsock error " + std::to_string(sendError) + ")");
		} else {
			s_.Fail(Failure::PeerLeft, "the other machine stopped answering");
		}
	}

	const FighterSeat seat_;
	WatcherStreams watchers_; // P1's
	int appliedDelay_ = -1;
};

class RollbackSession::SyncTestRole final : public GgpoPlayRole {
public:
	SyncTestRole(RollbackSession& session, const SyncTestSeat& seat) : GgpoPlayRole(session), seat_(seat) {}

	const char* Open(GGPOSessionCallbacks& callbacks) override
	{
		char name[sizeof(kGameName)];
		std::snprintf(name, sizeof(name), "%s", kGameName); // the synctest's API takes a mutable name
		if (ggpo_start_synctest(&s_.session_, &callbacks, name, kMaxMachines, sizeof(SfxtInput), seat_.distance) != GGPO_OK ||
			!s_.session_) {
			s_.session_ = nullptr;
			return "ggpo_start_synctest failed";
		}
		for (int p = 0; p < kMaxMachines; ++p) {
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
