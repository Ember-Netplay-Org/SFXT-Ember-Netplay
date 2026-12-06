// RollbackSession: the watching session's half (docs/design/EMBER_SPECTATE.md, "The watching session", "Catch-up"). GGPO's spectator backend holds one link,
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

const char* RollbackSession::StartWatch(GGPOSessionCallbacks& callbacks)
{
	// The spectator backend takes no frame delay and no disconnect settings: the
	// stream watch below bounds a stream that never runs, and the room ends a
	// link that goes quiet later.
	char game[] = "sfxt-ember";
	char host[sizeof(GGPOPlayer{}.u.remote.ip_address)];
	std::snprintf(host, sizeof(host), "%s", config_.remotes[0].host.c_str());
	if (ggpo_start_spectating(&session_, &callbacks, game, config_.players, sizeof(SfxtInput), config_.localPort, host,
			config_.remotes[0].port) != GGPO_OK ||
		!session_) {
		session_ = nullptr;
		return "ggpo_start_spectating failed (is the local port free?)";
	}
	run_.streamWatch.Start(NowMs(), true);
	return nullptr;
}

// The watcher's frames: what P1 streamed, played one per step and more while behind. GGPO's spectator backend never
// predicts: a frame P1 has not sent is a wait, and every frame it hands over is confirmed, so nothing is told to GGPO
// about ignored inputs and nothing rolls back. The backend saves nothing either: End saves each frame here.
class RollbackSession::WatchedFrames final : public RollbackSession::FrameSource {
public:
	StepResult Step(RollbackSession& s, const SfxtInput& local) const override
	{
		if (!s.Idle(sf4e::diag::OP_GGPO_IDLE_PRE_SIM)) return StepResult::Failed;
		if (s.run_.streamWatch.Poll(NowMs(), false) != sf4e::SpectatorStreamWatch::Step::Wait) {
			char why[64];
			std::snprintf(why, sizeof(why), "P1's stream did not start within %llu s",
				static_cast<unsigned long long>(sf4e::SpectatorPolicy::StreamSyncTimeoutMs / 1000));
			s.Fail(Failure::PeerLeft, why);
			return StepResult::Failed;
		}
		if (!s.run_.gate.CanAdvanceDeterministicFrame()) return StepResult::Waiting;
		if (const std::optional<StepResult> stopped = s.AdvanceLive(*this, local)) return *stopped;
		// The backlog after this step's own frame, as SF4's CatchUpSpectator reads it.
		const int backlog = s.WatchedBacklog();
		s.run_.stats.largestBacklog = (std::max)(s.run_.stats.largestBacklog, backlog + 1);
		const int extra = sf4e::SpectatorCatchUp::ExtraFrames(backlog);
		for (int played = 0; played < extra; ++played) {
			if (const std::optional<StepResult> stopped = s.AdvanceLive(*this, local)) {
				return *stopped == StepResult::Failed ? *stopped : StepResult::Advanced;
			}
			++s.run_.stats.caughtUp;
		}
		return StepResult::Advanced;
	}
	std::optional<StepResult> Begin(RollbackSession& s, const SfxtInput&) const override
	{
		// Frame 0, the battle's first state, is saved before the first frame runs, as GGPO saves it on the fighters before
		// their first input.
		if (s.run_.timeline.Held() < 0 && !s.SaveWatched(0)) return StepResult::Failed;
		return std::nullopt;
	}
	std::optional<StepResult> Inputs(RollbackSession& s, FrameInputs& synced) const override
	{
		int disconnectFlags = 0;
		const GGPOErrorCode result =
			ggpo_synchronize_input(s.session_, synced.machine.data(), static_cast<int>(sizeof(synced.machine)), &disconnectFlags);
		if (s.DrainPendingAbort()) return StepResult::Failed;
		// The spectator backend answers these for a frame P1 has not sent yet: it never predicts.
		if (result == GGPO_ERRORCODE_NOT_SYNCHRONIZED) return StepResult::Waiting;
		if (result == GGPO_ERRORCODE_PREDICTION_THRESHOLD) {
			++s.run_.stats.stalls;
			return StepResult::PredictionStall;
		}
		if (!GGPO_SUCCEEDED(result)) {
			// The frame was overwritten before it was played (the backlog outgrew GGPO's ring): the rest of the stream
			// cannot be played.
			char why[96];
			std::snprintf(why, sizeof(why), "P1's stream broke at frame %d (synchronize_input returned %d)", s.Frame(), static_cast<int>(result));
			s.Fail(Failure::GgpoRefused, why);
			return StepResult::Failed;
		}
		return std::nullopt;
	}
	std::optional<StepResult> End(RollbackSession& s, int frame) const override
	{
		if (s.FailedByGame()) return StepResult::Failed;
		if (const GGPOErrorCode advanced = ggpo_advance_frame(s.session_); !GGPO_SUCCEEDED(advanced)) {
			char why[64];
			std::snprintf(why, sizeof(why), "advance_frame returned %d", static_cast<int>(advanced));
			s.Fail(Failure::GgpoRefused, why);
			return StepResult::Failed;
		}
		if (s.DrainPendingAbort() || !s.SaveWatched(frame + 1)) return StepResult::Failed;
		return std::nullopt;
	}
};

const RollbackSession::FrameSource& RollbackSession::WatchedSource()
{
	static const WatchedFrames source;
	return source;
}

bool RollbackSession::SaveWatched(int frame)
{
	run_.timeline.Saved(frame);
	const int slot = frame % SavePool::kSlots;
	if (!game_.Save(slot, frame)) {
		if (!FailedByGame()) Fail(Failure::StateLost, "the game refused a save");
		return false;
	}
	if (run_.checkpoints.Wants(frame)) run_.checkpoints.Saved(frame, game_.HashSlot(slot, HashScope::Peers));
	return true;
}

int RollbackSession::WatchedBacklog() const
{
	int frames = -1;
	if (!session_ || !Watching() || !GGPO_SUCCEEDED(ggpo_get_spectator_backlog(session_, &frames))) return -1;
	return frames;
}

} // namespace sfxt::netplay
