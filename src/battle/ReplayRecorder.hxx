#pragma once

// Writes one room match's replay as it is played (docs/design/EMBER_REPLAYS.md section 3): the start of the file (its
// header) at once, then the session, the frames as they become final, in batches of kBatchFrames, each confirmed
// checkpoint with the batch that reaches its frame, the result, and the end. Every piece goes to the sink as whole
// records (ReplayFile.hxx), so a recording that stops anywhere (the game crashed) leaves a file that reads up to its
// last whole record: at most one batch of frames, half a second, is lost with it.
//
// The frames come from the session's InputHistory: the recorder keeps its own place in it. Frames the history no longer
// holds (the recorder was not followed for over InputHistory::kFrames frames) stop the frames there, and the end then
// says Cut. Game thread. Pure: the sink is the file (ember/ReplayRecording) or a test's buffer.

#include "battle/ReplayFile.hxx"
#include "netplay/CheckpointLog.hxx"
#include "netplay/InputHistory.hxx"

#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sfxt::battle {

class ReplayRecorder {
public:
	// Takes whole records in order. False: the bytes were not taken, and the recording stops (Lost says why).
	using Sink = std::function<bool(std::string_view bytes)>;
	// Half a second of frames.
	static constexpr int kBatchFrames = 30;

	// A new recording into `sink`, which gets the file's start and its header now. False when the sink refused them
	// (nothing is recorded). Only when not Recording. `firstFrame` is the session frame the recording starts at (a game
	// that went on in place starts at its restart): the history is read from there, and the file numbers its frames and
	// checkpoints from 0, as a battle that starts fresh expects.
	bool Begin(const replay::Header& header, int firstFrame, Sink sink);
	// The session started: this copy's side, its delay, the names. Before any frame.
	void Session(const replay::Session& session);
	// The frames `history` made final since the last call, and the battle's confirmed checkpoints so far (in frame
	// order, from the battle's first): full batches of frames are written, and the checkpoints they reach.
	void Follow(const netplay::InputHistory& history, std::span<const netplay::Checkpoint> checkpoints);
	void Result(const replay::Result& result);
	// The frames held back and the checkpoints they reach, then the end; the sink is let go. A recording whose frames
	// stopped early (Lost) ends Cut, whatever `end` says.
	void Finish(replay::End end, std::span<const netplay::Checkpoint> checkpoints);
	// Lets the sink go with nothing more written: the file is thrown away (a copy that only watches the match). The next
	// Begin starts a new recording.
	void Abandon() { sink_ = nullptr; }

	bool Recording() const { return static_cast<bool>(sink_); }
	// Frames read from the history: written, or held for the next batch.
	int Frames() const { return next_ - start_; }
	int WrittenFrames() const { return written_; }
	// Why the frames stopped before the match did; empty while they go on.
	const std::string& Lost() const { return lost_; }

private:
	void Write(const std::string& bytes);
	void WriteFrames();
	void WriteCheckpoints(std::span<const netplay::Checkpoint> checkpoints);
	void Stop(std::string why);

	Sink sink_;
	std::vector<netplay::FrameInputs> held_;
	int start_ = 0;   // the session frame the recording starts at
	int next_ = 0;    // the next frame to read from the history
	int written_ = 0; // frames written
	std::size_t checkpointsWritten_ = 0;
	std::vector<netplay::Checkpoint> rebased_; // the checkpoints of this recording, their frames from 0
	std::string lost_;
};

} // namespace sfxt::battle
