// RollbackSession: the replay's role (RollbackSession.hxx, "Seats and roles"; docs/design/EMBER_REPLAYS.md, "Playback").
// A replay file holds every frame of a match as both fighters made it final: the pads the game got and the frame's
// decisions (the intro's skip, the WIN's rematch prompt); played on the same launch and seed, they take the battle
// through the same states. There is no GGPO and no peer: the session
// runs from its start, plays one recorded frame per step, never predicts and never loads. It saves every frame as the
// watcher does (frame 0 before the first input, then each frame after the one before it), so the game's presentation
// keeps a fighter's regime and the checkpoints are hashed from those saves, comparable with the file's own. After the
// file's last frame every step answers Ended and plays nothing: the battle then leaves (NetplayBattle). A file that
// ended early (the game or the PC stopped while it was recorded) simply has fewer frames.

#include "RollbackSession.hxx"

#include <algorithm>

namespace sfxt::netplay {

class RollbackSession::ReplayRole final : public RollbackSession::Role {
public:
	ReplayRole(RollbackSession& session, const ReplaySeat& seat) : Role(session), seat_(seat) {}

	const char* Open(GGPOSessionCallbacks&) override { return nullptr; } // no backend: nothing to synchronize with
	void Started() override
	{
		s_.run_.gate.OnRunning();
		Logf(s_.config_.log, "session: playing a replay of %zu frames", seat_.frames.size());
	}
	StepResult Step(const SfxtInput& local) override
	{
		if (!s_.run_.gate.CanAdvanceDeterministicFrame()) return StepResult::Waiting;
		if (const std::optional<StepResult> stopped = s_.AdvanceLive(local)) return *stopped;
		return StepResult::Advanced;
	}
	std::optional<StepResult> Begin(const SfxtInput&) override
	{
		if (s_.run_.timeline.Held() < 0 && !s_.SaveForward(0)) return StepResult::Failed;
		return std::nullopt;
	}
	std::optional<StepResult> Inputs(FrameSource& source) override
	{
		const std::size_t frame = static_cast<std::size_t>(s_.Frame());
		if (frame >= seat_.frames.size()) return StepResult::Ended;
		source.record = &seat_.frames[frame];
		return std::nullopt;
	}
	std::optional<StepResult> End(int frame) override
	{
		if (s_.FailedByGame() || !s_.SaveForward(frame + 1)) return StepResult::Failed;
		return std::nullopt;
	}
	void Poll() override {}
	// Every frame played was final when it was recorded.
	int LastConfirmed() const override { return (std::max)(s_.run_.timeline.Held() - 1, -1); }

private:
	const ReplaySeat seat_;
};

std::unique_ptr<RollbackSession::Role> RollbackSession::ReplayFor(RollbackSession& session, const ReplaySeat& seat)
{
	return std::make_unique<ReplayRole>(session, seat);
}

} // namespace sfxt::netplay
