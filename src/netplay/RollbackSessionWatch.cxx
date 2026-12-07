// RollbackSession: the watcher's role (docs/design/EMBER_SPECTATE.md, "The watching session", "Catch-up"). GGPO's spectator backend holds one link,
// to P1, which streams every frame both fighters have confirmed; this copy plays those frames, one per step and more
// while it is behind (the library's SpectatorCatchUp), on the same inputs the fighters played, so it reaches the same
// states. It never predicts and never loads. It saves every frame where a fighter's GGPO does (frame 0 before the first
// input, then each frame after the one before it), into the game's slots in turn, so the game's presentation (the HUD's
// history, the effects' ring, the sound stubs) runs exactly as on a fighter with no rollback; and it hashes the
// checkpoints from those saves, which are confirmed as soon as they are made.

#include "RollbackSession.hxx"

#include "SpectatorCatchUp.hxx"
#include "sf4e__RollbackDiagnostics.hxx"

#include <algorithm>
#include <cstdio>

namespace sfxt::netplay {

class RollbackSession::WatcherRole final : public RollbackSession::Role {
public:
	WatcherRole(RollbackSession& session, const WatcherSeat& seat) : Role(session), seat_(seat) {}

	const char* Open(GGPOSessionCallbacks& callbacks) override
	{
		// The spectator backend takes no frame delay and no disconnect settings: the
		// stream watch below bounds a stream that never runs, and the room ends a
		// link that goes quiet later.
		char game[] = "sfxt-ember";
		char host[sizeof(GGPOPlayer{}.u.remote.ip_address)];
		std::snprintf(host, sizeof(host), "%s", seat_.link.remote.host.c_str());
		if (ggpo_start_spectating(&s_.session_, &callbacks, game, kMaxMachines, sizeof(SfxtInput), seat_.link.localPort, host,
				seat_.link.remote.port) != GGPO_OK ||
			!s_.session_) {
			s_.session_ = nullptr;
			return "ggpo_start_spectating failed (is the local port free?)";
		}
		streamWatch_.Start(NowMs(), true);
		return nullptr;
	}
	void Started() override
	{
		Logf(s_.config_.log, "session: watching, port %u <- P1 at %s:%u", seat_.link.localPort, seat_.link.remote.host.c_str(),
			seat_.link.remote.port);
	}
	// P1's frames, one per step and more while behind.
	StepResult Step(const SfxtInput& local) override
	{
		if (!s_.Idle(sf4e::diag::OP_GGPO_IDLE_PRE_SIM)) return StepResult::Failed;
		if (streamWatch_.Poll(NowMs(), false) != sf4e::SpectatorStreamWatch::Step::Wait) {
			char why[64];
			std::snprintf(why, sizeof(why), "P1's stream did not start within %llu s",
				static_cast<unsigned long long>(sf4e::SpectatorPolicy::StreamSyncTimeoutMs / 1000));
			s_.Fail(Failure::PeerLeft, why);
			return StepResult::Failed;
		}
		if (!s_.run_.gate.CanAdvanceDeterministicFrame()) return StepResult::Waiting;
		if (const std::optional<StepResult> stopped = s_.AdvanceLive(local)) return *stopped;
		// The backlog after this step's own frame, as SF4's CatchUpSpectator reads it.
		const int backlog = Backlog();
		catchUp_.largestBacklog = (std::max)(catchUp_.largestBacklog, backlog + 1);
		const int extra = sf4e::SpectatorCatchUp::ExtraFrames(backlog);
		for (int played = 0; played < extra; ++played) {
			if (const std::optional<StepResult> stopped = s_.AdvanceLive(local)) {
				return *stopped == StepResult::Failed ? *stopped : StepResult::Advanced;
			}
			++catchUp_.caughtUp;
		}
		return StepResult::Advanced;
	}
	std::optional<StepResult> Begin(const SfxtInput&) override
	{
		// Frame 0, the battle's first state, is saved before the first frame runs, as GGPO saves it on the fighters before
		// their first input.
		if (s_.run_.timeline.Held() < 0 && !s_.SaveForward(0)) return StepResult::Failed;
		return std::nullopt;
	}
	std::optional<StepResult> Play() override
	{
		FrameInputs synced;
		int disconnectFlags = 0;
		const GGPOErrorCode result =
			ggpo_synchronize_input(s_.session_, synced.machine.data(), static_cast<int>(sizeof(synced.machine)), &disconnectFlags);
		if (s_.DrainPendingAbort()) return StepResult::Failed;
		// The spectator backend answers these for a frame P1 has not sent yet: it never predicts.
		if (result == GGPO_ERRORCODE_NOT_SYNCHRONIZED) return StepResult::Waiting;
		if (result == GGPO_ERRORCODE_PREDICTION_THRESHOLD) {
			++s_.run_.stats.stalls;
			return StepResult::PredictionStall;
		}
		if (!GGPO_SUCCEEDED(result)) {
			// The frame was overwritten before it was played (the backlog outgrew GGPO's ring): the rest of the stream
			// cannot be played.
			char why[96];
			std::snprintf(why, sizeof(why), "P1's stream broke at frame %d (synchronize_input returned %d)", s_.Frame(), static_cast<int>(result));
			s_.Fail(Failure::GgpoRefused, why);
			return StepResult::Failed;
		}
		s_.PlayFrame(synced, FramePass::Live);
		return std::nullopt;
	}
	std::optional<StepResult> End(int frame) override
	{
		if (s_.FailedByGame()) return StepResult::Failed;
		if (const GGPOErrorCode advanced = ggpo_advance_frame(s_.session_); !GGPO_SUCCEEDED(advanced)) {
			char why[64];
			std::snprintf(why, sizeof(why), "advance_frame returned %d", static_cast<int>(advanced));
			s_.Fail(Failure::GgpoRefused, why);
			return StepResult::Failed;
		}
		if (s_.DrainPendingAbort() || !s_.SaveForward(frame + 1)) return StepResult::Failed;
		return std::nullopt;
	}
	void Poll() override { s_.Idle(sf4e::diag::OP_GGPO_IDLE); }
	bool TakeEvent(const GGPOEvent& info) override
	{
		switch (info.code) {
		case GGPO_EVENTCODE_RUNNING:
			streamWatch_.OnRunning();
			return false;
		case GGPO_EVENTCODE_DISCONNECTED_FROM_PEER:
			s_.run_.disconnectTimeoutMs = 0;
			s_.Fail(Failure::PeerLeft, "P1's stream ended");
			return true;
		default:
			return false;
		}
	}
	// A watcher plays only frames P1 confirmed: the last one it played.
	int LastConfirmed() const override { return (std::max)(s_.run_.timeline.Held() - 1, -1); }
	// A watcher has nothing to take back: GGPO's spectator backend never loads. If it asks, GGPO is no longer the stream
	// this session was built on, and the frames after a load would be played from the wrong state, so the session ends
	// rather than load a save of its own.
	const char* RefusesLoad() const override { return "GGPO asked a watcher to load a save"; }
	void Closed() const override
	{
		Logf(s_.config_.log, "session: watched %llu frames, %llu played catching up, largest backlog %d",
			static_cast<unsigned long long>(s_.run_.stats.advanced), static_cast<unsigned long long>(catchUp_.caughtUp),
			catchUp_.largestBacklog);
	}
	int Backlog() const override
	{
		int frames = -1;
		if (!s_.session_ || !GGPO_SUCCEEDED(ggpo_get_spectator_backlog(s_.session_, &frames))) return -1;
		return frames;
	}
	std::optional<CatchUp> Catching() const override { return catchUp_; }

private:
	const WatcherSeat seat_;
	sf4e::SpectatorStreamWatch streamWatch_; // P1's stream must start running in time
	CatchUp catchUp_;
};

std::unique_ptr<RollbackSession::Role> RollbackSession::WatcherFor(RollbackSession& session, const WatcherSeat& seat)
{
	return std::make_unique<WatcherRole>(session, seat);
}

} // namespace sfxt::netplay
