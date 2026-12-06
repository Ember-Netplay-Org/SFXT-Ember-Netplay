#include "battle/ReplayRecorder.hxx"

#include <utility>

namespace sfxt::battle {

bool ReplayRecorder::Begin(const replay::Header& header, int firstFrame, Sink sink)
{
	if (Recording() || !sink) return false;
	held_.clear();
	start_ = next_ = firstFrame;
	written_ = 0;
	checkpointsWritten_ = 0;
	lost_.clear();
	if (!sink(replay::EncodeStart(header))) return false;
	sink_ = std::move(sink);
	return true;
}

void ReplayRecorder::Session(const replay::Session& session)
{
	Write(replay::EncodeSession(session));
}

void ReplayRecorder::Follow(const netplay::InputHistory& history, std::span<const netplay::Checkpoint> checkpoints)
{
	if (!Recording()) return;
	for (; lost_.empty() && next_ < history.Final(); ++next_) {
		const netplay::FrameInputs* inputs = history.At(next_);
		if (!inputs) {
			Stop("frame " + std::to_string(next_) + " was no longer held when the recording read it");
			break;
		}
		if (static_cast<std::size_t>(next_ - start_) >= replay::kMostFrames) {
			Stop("the match ran past the frames a replay holds");
			break;
		}
		held_.push_back(*inputs);
		if (static_cast<int>(held_.size()) == kBatchFrames) WriteFrames();
	}
	WriteCheckpoints(checkpoints);
}

void ReplayRecorder::Result(const replay::Result& result)
{
	replay::Result recorded = result;
	recorded.stateFrame -= start_;
	Write(replay::EncodeResult(recorded));
}

void ReplayRecorder::Finish(replay::End end, std::span<const netplay::Checkpoint> checkpoints)
{
	if (!Recording()) return;
	WriteFrames();
	WriteCheckpoints(checkpoints);
	if (!lost_.empty()) end = {replay::EndKind::Cut, lost_};
	Write(replay::EncodeEnd(end));
	sink_ = nullptr;
}

void ReplayRecorder::Write(const std::string& bytes)
{
	if (Recording() && !sink_(bytes)) {
		sink_ = nullptr;
		Stop("the file could not be written");
	}
}

void ReplayRecorder::WriteFrames()
{
	if (held_.empty()) return;
	Write(replay::EncodeFrames(written_, held_));
	written_ += static_cast<int>(held_.size());
	held_.clear();
}

// The checkpoints not written yet whose frames are written: a checkpoint names a state frame, the state after that many
// frames, so it needs no frame past the written ones.
void ReplayRecorder::WriteCheckpoints(std::span<const netplay::Checkpoint> checkpoints)
{
	// A recording that starts in the middle of a battle (a game that went on in place) skips the checkpoints of the games
	// before it, and numbers its own from 0.
	while (checkpointsWritten_ < checkpoints.size() && checkpoints[checkpointsWritten_].frame < start_) ++checkpointsWritten_;
	std::size_t end = checkpointsWritten_;
	while (end < checkpoints.size() && checkpoints[end].frame - start_ <= written_) ++end;
	if (end == checkpointsWritten_) return;
	rebased_.clear();
	rebased_.reserve(end - checkpointsWritten_);
	for (std::size_t i = checkpointsWritten_; i < end; ++i)
		rebased_.push_back({checkpoints[i].frame - start_, checkpoints[i].hash});
	Write(replay::EncodeCheckpoints(rebased_));
	checkpointsWritten_ = end;
}

void ReplayRecorder::Stop(std::string why)
{
	if (lost_.empty()) lost_ = std::move(why);
}

} // namespace sfxt::battle
