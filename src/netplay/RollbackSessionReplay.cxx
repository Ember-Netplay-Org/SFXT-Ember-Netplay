// RollbackSession: the replay's role (RollbackSession.hxx, "Seats and roles"; docs/design/EMBER_REPLAYS.md, "Playback").
// A replay file holds every frame of a match as both fighters made it final: the pads the game got and the frame's
// decisions (the intro's skip, the WIN's rematch prompt); played on the same launch and seed, they take the battle
// through the same states. Without a viewer the session plays and saves one frame per step. The viewer may pause,
// play a batch, restore a fight state or substitute practice inputs. Each frame in a batch still passes through Play
// and End: the game's input gate can change mid-batch. Only frames following the file contribute checkpoints.
// After the file's last frame every step answers Ended and the battle leaves (NetplayBattle).
//
// With a side late (ReplaySeat::late, a lab build's) the session plays as a fighter's does against that side: each step
// first takes the late side's inputs that are in by now, and when one contradicts the guess a frame was played on, loads
// that frame and plays on to the newest again (each frame saved again, its checkpoint hashed again); the live frame plays
// on GGPO's guess (LateInputs.hxx). A checkpoint is confirmed once every input before it is in, so the checkpoints compared
// with the file's are the ones a fighter's session would have sent.

#include "RollbackSession.hxx"

#include <algorithm>

namespace sfxt::netplay {

class RollbackSession::ReplayRole final : public RollbackSession::Role {
public:
	ReplayRole(RollbackSession& session, const ReplaySeat& seat) : Role(session), seat_(seat), inputs_(seat_.frames, seat_.late) {}

	const char* Open(GGPOSessionCallbacks&) override { return nullptr; } // no backend: nothing to synchronize with
	void Started() override
	{
		s_.run_.gate.OnRunning();
		Logf(s_.config_.log, "session: playing a replay of %zu frames", seat_.frames.size());
		if (seat_.late.frames > 0)
			Logf(s_.config_.log, "session: P%d's inputs come %d frame(s) late: GGPO's guesses and rollbacks", seat_.late.side + 1,
			     seat_.late.frames);
	}
	StepResult Step(const SfxtInput& local) override
	{
		if (!s_.run_.gate.CanAdvanceDeterministicFrame()) return StepResult::Waiting;
		const int count = seat_.driver ? seat_.driver->Frames(s_.Frame(), !s_.game_.InputsIgnored()) : 1;
		if (!count) return StepResult::Waiting;
		for (int i = 0; i < count; ++i) {
			if (i) s_.game_.BetweenReplayFrames(); // the application handles the final tick
			if (!CatchUp()) return StepResult::Failed;
			if (const std::optional<StepResult> stopped = s_.AdvanceLive(local)) return *stopped;
		}
		return StepResult::Advanced;
	}
	std::optional<StepResult> Begin(const SfxtInput& local) override
	{
		local_ = local;
		if (s_.run_.timeline.Held() < 0 && !s_.SaveForward(0)) return StepResult::Failed;
		return std::nullopt;
	}
	std::optional<StepResult> Play() override
	{
		const int frame = s_.Frame();
		if (static_cast<std::size_t>(frame) >= seat_.frames.size()) return StepResult::Ended;
		const bool ignored = s_.game_.InputsIgnored();
		FrameRecord record = inputs_.Play(frame, ignored);
		if (auto* driver = seat_.driver) {
			if (!driver->FollowingFile()) driver->Drive(record, local_);
			else if (!ignored) driver->ObserveInput(frame);
		}
		s_.PlayRecorded(record, FramePass::Live);
		return std::nullopt;
	}
	std::optional<StepResult> End(int frame) override
	{
		if (s_.FailedByGame()) return StepResult::Failed;
		const int next = frame + 1;
		if (!seat_.driver || seat_.late.frames) {
			if (!s_.SaveForward(next)) return StepResult::Failed;
			return std::nullopt;
		}
		auto& log = s_.run_.checkpoints;
		const bool file = seat_.driver->FollowingFile();
		const bool verify = file && log.Wants(next);
		CheckpointHash hash;
		if (!s_.game_.CaptureReplay(next, file, verify ? &hash : nullptr)) {
			if (!s_.FailedByGame()) s_.Fail(Failure::StateLost, "could not keep the replay frame");
			return StepResult::Failed;
		}
		if (verify) log.Saved(next, hash);
		s_.run_.timeline.Saved(next);
		return std::nullopt;
	}
	void Poll() override {}
	// Every frame played was final when it was recorded, once its inputs are in here (a late side's).
	int LastConfirmed() const override { return (std::min)((std::max)(s_.run_.timeline.Held() - 1, -1), inputs_.Known()); }

private:
	// The late side's inputs in by now: back to the first frame played on a guess they contradict, and on to the newest.
	bool CatchUp()
	{
		const int newest = s_.Frame();
		const std::optional<int> wrong = inputs_.Arrived(newest);
		if (!wrong) return true;
		if (!s_.LoadForward(*wrong)) return false;
		for (int frame = *wrong; frame < newest; ++frame) {
			s_.PlayRecorded(inputs_.Play(frame, s_.game_.InputsIgnored()), FramePass::Resim);
			s_.Resimulated();
			if (s_.FailedByGame() || !s_.SaveForward(frame + 1)) return false;
		}
		return true;
	}

	// RoleFor receives the session's own config_.seat, which outlives the role.
	const ReplaySeat& seat_;
	SfxtInput local_;
	LateInputs inputs_; // over seat_.frames
};

std::optional<int> RollbackSession::RestoreReplay(int target)
{
	const auto* replay = std::get_if<ReplaySeat>(&config_.seat);
	if (!Running() || !replay || replay->late.frames) return std::nullopt;
	const auto restored = game_.RestoreReplay(target);
	if (!restored) {
		FailedByGame();
		return std::nullopt;
	}
	const int frame = *restored;
	NoteLoad(Frame() - frame);
	run_.timeline.Saved(frame);
	const auto before = std::span(replay->frames).first(static_cast<std::size_t>(frame));
	run_.inputs.RestoreReplay(before);
	run_.lastInputs = before.empty() ? FrameInputs{} : before.back().inputs;
	run_.checkpoints.Reset();
	game_.AfterFrame();
	return frame;
}

std::unique_ptr<RollbackSession::Role> RollbackSession::ReplayFor(RollbackSession& session, const ReplaySeat& seat)
{
	return std::make_unique<ReplayRole>(session, seat);
}

} // namespace sfxt::netplay
