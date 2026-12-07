// ReplayRecorder (src/battle; docs/design/EMBER_REPLAYS.md section 3) into a memory sink, fed from an InputHistory as a
// session fills it: the bytes it has handed over at any moment read as a replay (a crash then leaves that file), with at
// most one batch of frames held back; a finished recording reads whole; a recorder that fell behind the history ends Cut;
// a sink that refuses stops the recording.

#include "ReplayFixtures.hxx"

#include "battle/ReplayRecorder.hxx"

#include <algorithm>
#include <string>

using namespace sfxt::replay;
using sfxt::battle::ReplayRecorder;
using sfxt::netplay::Checkpoint;
using sfxt::netplay::FrameRecord;
using sfxt::netplay::InputHistory;
using testing::CheckSameHeader;
using testing::SampleFrames;
using testing::SampleHeader;

namespace {

// A session as the history sees it: frames played (with a guess replaced by a rollback now and then) and confirmed a few
// frames behind.
constexpr int kRollbackDepth = 8; // GGPO's prediction window: no rollback goes deeper

struct FakeSession {
	InputHistory history;
	std::vector<FrameRecord> frames;
	std::vector<Checkpoint> checkpoints;
	int played = 0;

	explicit FakeSession(int count) : frames(SampleFrames(count)) {}

	// Plays `count` more frames (count + pending at most kRollbackDepth, as GGPO's window allows), confirms all but the
	// newest `pending`, and publishes the checkpoints confirmed.
	void Play(int count, int pending = 3)
	{
		for (int i = 0; i < count; ++i, ++played) {
			FrameRecord guess = frames[static_cast<std::size_t>(played)];
			guess.inputs.machine[1].pad[0] = 0x7777; // P2's input guessed wrong first
			history.Played(played, guess);
		}
		// The rollback: the unconfirmed frames played again on the real inputs.
		for (int frame = (std::max)(history.Final(), played - kRollbackDepth); frame < played; ++frame) history.Played(frame, frames[static_cast<std::size_t>(frame)]);
		history.Confirm(played - pending);
		for (int frame = 30; frame <= history.Final(); frame += 30) {
			if (checkpoints.empty() || checkpoints.back().frame < frame) checkpoints.push_back({frame, static_cast<std::uint64_t>(frame) * 31});
		}
	}
};

Replay Read(const std::string& bytes)
{
	Replay replay;
	std::string error;
	REQUIRE_MESSAGE(Decode(bytes, &replay, &error), error);
	return replay;
}

ReplayRecorder::Sink Into(std::string& file)
{
	return [&file](std::string_view bytes) {
		file.append(bytes);
		return true;
	};
}

const Session kSession{0, 2, {"player1", "player2"}};

} // namespace

TEST_CASE("the bytes handed over so far are a replay: what a crash leaves")
{
	std::string file;
	ReplayRecorder recorder;
	REQUIRE(recorder.Begin(SampleHeader(), Into(file)));
	CheckSameHeader(Read(file).header, SampleHeader()); // a crash while loading the battle leaves the launch
	recorder.Session(kSession);

	FakeSession session(600);
	for (int tick = 0; tick < 100; ++tick) {
		session.Play(2);
		recorder.Follow(session.history, session.checkpoints);
		const Replay crashed = Read(file);
		CHECK(EndedEarly(crashed));
		CHECK(crashed.stopped.empty()); // the sink got whole records only
		REQUIRE(crashed.session);
		CHECK(*crashed.session == kSession);
		// Every final frame is in but the batch held back, and each is the real input, never the guess.
		CHECK(static_cast<int>(crashed.frames.size()) == recorder.WrittenFrames());
		CHECK(session.history.Final() - recorder.WrittenFrames() < ReplayRecorder::kBatchFrames);
		CHECK(std::equal(crashed.frames.begin(), crashed.frames.end(), session.frames.begin()));
		for (const Checkpoint& checkpoint : crashed.checkpoints) CHECK(checkpoint.frame <= recorder.WrittenFrames());
	}
}

TEST_CASE("a finished recording reads whole, the held frames written at the end")
{
	std::string file;
	ReplayRecorder recorder;
	REQUIRE(recorder.Begin(SampleHeader(), Into(file)));
	recorder.Session(kSession);
	FakeSession session(500);
	while (session.played < 500) {
		session.Play(5, session.played + 5 == 500 ? 0 : 3);
		recorder.Follow(session.history, session.checkpoints);
	}
	const Result result{480, 479, 1, {0, 2}};
	recorder.Result(result);
	recorder.Finish({EndKind::Finished, {}}, session.checkpoints);
	CHECK(!recorder.Recording());

	const Replay replay = Read(file);
	CHECK(replay.frames == session.frames);
	CHECK(replay.checkpoints == session.checkpoints);
	REQUIRE(replay.games.size() == 1);
	CHECK(replay.games[0] == result);
	CHECK(!EndedEarly(replay));
	CHECK(replay.stopped.empty());
}

// A battle that went on in place records into the same file: its Result records list the games in the order played.
TEST_CASE("a battle that restarts in place keeps one file, its results listing the games")
{
	std::string file;
	ReplayRecorder recorder;
	REQUIRE(recorder.Begin(SampleHeader(), Into(file)));
	FakeSession session(200);
	// Small chunks, as the sibling tests play them: every frame is rolled back to its real input, never a guess.
	while (session.played < 120) {
		session.Play(5, 3);
		recorder.Follow(session.history, session.checkpoints);
	}
	const Result first{90, 87, 0, {0, 1}};
	recorder.Result(first);
	while (session.played < 200) {
		session.Play(5, session.played + 5 == 200 ? 0 : 3);
		recorder.Follow(session.history, session.checkpoints);
	}
	const Result second{190, 187, 1, {1, 0}};
	recorder.Result(second);
	recorder.Finish({EndKind::Finished, {}}, session.checkpoints);
	const Replay replay = Read(file);
	CHECK(replay.games.size() == 2);
	CHECK(replay.games[0] == first);
	CHECK(replay.games[1] == second);
	CHECK(replay.frames == session.frames);
}

TEST_CASE("a recorder that fell behind the history ends Cut where its frames stop")
{
	std::string file;
	ReplayRecorder recorder;
	REQUIRE(recorder.Begin(SampleHeader(), Into(file)));
	FakeSession session(InputHistory::kFrames + 200);
	while (session.played < 60) {
		session.Play(5);
		recorder.Follow(session.history, session.checkpoints);
	}
	// No Follow meanwhile: the ring drops frames the recorder has not read.
	while (session.played < 60 + InputHistory::kFrames + 100) session.Play(5);
	recorder.Follow(session.history, session.checkpoints);
	CHECK(!recorder.Lost().empty());
	recorder.Finish({EndKind::Finished, {}}, session.checkpoints);

	const Replay replay = Read(file);
	CHECK(replay.frames.size() == static_cast<std::size_t>(recorder.Frames()));
	CHECK(std::equal(replay.frames.begin(), replay.frames.end(), session.frames.begin()));
	REQUIRE(replay.end);
	CHECK(replay.end->kind == EndKind::Cut);
	CHECK(EndedEarly(replay));
}

TEST_CASE("a sink that refuses stops the recording")
{
	std::string file;
	int accepted = 3; // the start, the session, one batch
	ReplayRecorder recorder;
	REQUIRE(recorder.Begin(SampleHeader(), [&](std::string_view bytes) {
		if (accepted == 0) return false;
		--accepted;
		file.append(bytes);
		return true;
	}));
	recorder.Session(kSession);
	FakeSession session(300);
	while (session.played < 200) session.Play(5);
	recorder.Follow(session.history, session.checkpoints);
	CHECK(!recorder.Recording());
	CHECK(!recorder.Lost().empty());
	recorder.Finish({EndKind::Finished, {}}, session.checkpoints); // nothing more is written
	const Replay replay = Read(file);
	CHECK(replay.frames.size() == static_cast<std::size_t>(ReplayRecorder::kBatchFrames));
	CHECK(EndedEarly(replay));
}

TEST_CASE("a sink that refuses the start records nothing")
{
	ReplayRecorder recorder;
	CHECK(!recorder.Begin(SampleHeader(), [](std::string_view) { return false; }));
	CHECK(!recorder.Recording());
}

TEST_CASE("an abandoned recording lets the next match record")
{
	// A copy that watched a match drops that match's file; its own next match is recorded.
	ReplayRecorder recorder;
	std::string watched, played;
	REQUIRE(recorder.Begin(SampleHeader(), Into(watched)));
	recorder.Abandon();
	CHECK(!recorder.Recording());
	CHECK(recorder.Begin(SampleHeader(), Into(played)));
	CHECK(recorder.Recording());
}
