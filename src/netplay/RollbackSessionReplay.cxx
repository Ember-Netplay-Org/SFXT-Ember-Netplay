// RollbackSession: the replay's role (RollbackSession.hxx, "Seats and roles"; docs/design/EMBER_REPLAYS.md, "Playback").
// A replay file holds every frame of a match as both fighters made it final: the pads the game got and the frame's
// decisions (the intro's skip, the WIN's rematch prompt); played on the same launch and seed, they take the battle
// through the same states. There is no GGPO and no peer: the session runs from its start and plays one recorded frame
// per step; on time it never predicts and never loads. It saves every frame as the watcher does (frame 0 before the
// first input, then each frame after the one before it), so the game's presentation
// keeps a fighter's regime and the checkpoints are hashed from those saves, comparable with the file's own. After the
// file's last frame every step answers Ended and plays nothing: the battle then leaves (NetplayBattle). A file that
// ended early (the game or the PC stopped while it was recorded) simply has fewer frames.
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
		FrameRecord record = inputs_.Play(frame, s_.game_.InputsIgnored());
		if (seat_.driver) seat_.driver->Drive(record, local_);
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

bool RollbackSession::RestoreReplay(int frame, int slot)
{
	const auto* replay = std::get_if<ReplaySeat>(&config_.seat);
	if (!Running() || !replay || replay->late.frames || frame < 0 || frame >= Frame()) return false;
	if (!LoadSaved(frame, slot)) return false;
	const auto before = std::span(replay->frames).first(static_cast<std::size_t>(frame));
	run_.inputs.RestoreReplay(before);
	run_.lastInputs = before.empty() ? FrameInputs{} : before.back().inputs;
	run_.checkpoints.Reset();
	game_.AfterFrame();
	return true;
}

std::unique_ptr<RollbackSession::Role> RollbackSession::ReplayFor(RollbackSession& session, const ReplaySeat& seat)
{
	return std::make_unique<ReplayRole>(session, seat);
}

} // namespace sfxt::netplay
