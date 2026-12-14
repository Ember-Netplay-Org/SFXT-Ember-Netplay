// The replay file (src/battle/ReplayFile, ReplayHeader; docs/design/EMBER_REPLAYS.md section 2): every record round
// trips; a file cut at any byte (a crash while it was written) reads as the whole records before the cut, ended early;
// a damaged or out-of-order record ends the reading there; and what is not a replay this build reads is refused.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "ReplayFixtures.hxx"

#include "ReplaySlots.hxx"

#include <algorithm>
#include <span>
#include <string>

using namespace sfxt::replay;
using sfxt::netplay::Checkpoint;
using sfxt::netplay::FrameRecord;
using testing::CheckSameHeader;
using testing::SampleFrames;
using testing::SampleHeader;

namespace {

const Session kSession{1, 2, {"player1", "player2"}};
const Result kResult{1830, 1829, 0, {2, 1}};

// A whole match's file, its frames in batches of 30 with the checkpoints they reach, as the recorder writes it.
std::string WholeFile(const std::vector<FrameRecord>& frames, const std::vector<Checkpoint>& checkpoints, const End& end)
{
	std::string file = EncodeStart(SampleHeader()) + EncodeSession(kSession);
	std::size_t written = 0, checkpointsWritten = 0;
	while (written < frames.size()) {
		const std::size_t batch = (std::min)(std::size_t{30}, frames.size() - written);
		file += EncodeFrames(static_cast<int>(written), std::span(frames).subspan(written, batch));
		written += batch;
		std::size_t reach = checkpointsWritten;
		while (reach < checkpoints.size() && static_cast<std::size_t>(checkpoints[reach].frame) <= written) ++reach;
		if (reach > checkpointsWritten) file += EncodeCheckpoints(std::span(checkpoints).subspan(checkpointsWritten, reach - checkpointsWritten));
		checkpointsWritten = reach;
	}
	return file + EncodeResult(kResult) + EncodeEnd(end);
}

std::vector<Checkpoint> SampleCheckpoints(int frames)
{
	std::vector<Checkpoint> checkpoints;
	for (int frame = 30; frame <= frames; frame += 30) checkpoints.push_back({frame, 0x1234567800000000ull + static_cast<std::uint64_t>(frame)});
	return checkpoints;
}

// Appends a record's CRC-32, little-endian, over the bytes given, as Record writes it (src/battle/ReplayFile.cxx).
void WithCrc(std::string& bytes)
{
	const std::uint32_t crc = sf4e::replayslots::Crc32(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
	for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<char>((crc >> (8 * i)) & 0xFF));
}

Replay Read(std::string_view bytes)
{
	Replay replay;
	std::string error;
	REQUIRE_MESSAGE(Decode(bytes, &replay, &error), error);
	return replay;
}

} // namespace

TEST_CASE("a spectator keeps both names without claiming a fighter seat")
{
	const Session spectator{std::nullopt, 0, {"player1", "player2"}};
	const auto start = EncodeStart(SampleHeader()) + EncodeSession(spectator);
	const auto frames = SampleFrames(120);
	const auto replay = Read(start + EncodeFrames(0, frames));
	REQUIRE(replay.session);
	CHECK(*replay.session == spectator);
	CHECK(replay.frames == frames);
	CHECK_FALSE(Read(start + EncodeSession(kSession)).stopped.empty());
}

TEST_CASE("a whole match round trips")
{
	const std::vector<FrameRecord> frames = SampleFrames(1900);
	const std::vector<Checkpoint> checkpoints = SampleCheckpoints(1900);
	const Replay replay = Read(WholeFile(frames, checkpoints, {EndKind::Finished, {}}));
	CheckSameHeader(replay.header, SampleHeader());
	REQUIRE(replay.session);
	CHECK(*replay.session == kSession);
	CHECK(replay.frames == frames);
	CHECK(replay.checkpoints == checkpoints);
	REQUIRE(replay.games.size() == 1);
	CHECK(replay.games[0] == kResult);
	REQUIRE(replay.end);
	CHECK(replay.end->kind == EndKind::Finished);
	CHECK(replay.stopped.empty());
	CHECK(!EndedEarly(replay));
}

TEST_CASE("held pads are runs: a quiet stretch costs one run")
{
	const std::vector<FrameRecord> quiet(30);
	const std::string record = EncodeFrames(0, quiet);
	CHECK(record.size() == 1 + 4 + (4 + 4 + 11) + 4); // kind, length, first frame, runs, one run, CRC
}

TEST_CASE("the frame's decisions are kept: a replay needs the intro's skip and the rematch's answer")
{
	std::vector<FrameRecord> frames(3);
	frames[1].inputs.machine[1].pad[0] = 0x0008;
	frames[1].decisions.introSkip = true;
	frames[1].decisions.rematch = sf4e::rematch::Win::End;
	const Replay replay = Read(EncodeStart(SampleHeader()) + EncodeFrames(0, frames));
	REQUIRE(replay.frames.size() == 3);
	CHECK(replay.frames[1].inputs.machine[1].pad[0] == 0x0008);
	CHECK(replay.frames[1].decisions.introSkip);
	CHECK(replay.frames[1].decisions.rematch == sf4e::rematch::Win::End);
	CHECK_FALSE(replay.frames[0].decisions.introSkip);
}

TEST_CASE("a fixed floor and all floors both read back")
{
	Header header = SampleHeader();
	header.launch.floors = sfxt::game::Floors::All();
	Replay replay = Read(EncodeStart(header));
	CHECK(replay.header.launch.floors == sfxt::game::Floors::All());
	header.launch.floors = sfxt::game::Floors::Fixed(0);
	replay = Read(EncodeStart(header));
	CHECK(replay.header.launch.floors == sfxt::game::Floors::Fixed(0));
}

TEST_CASE("a file cut at any byte reads as its whole records, ended early")
{
	const std::vector<FrameRecord> frames = SampleFrames(200);
	const std::vector<Checkpoint> checkpoints = SampleCheckpoints(200);
	const std::string whole = WholeFile(frames, checkpoints, {EndKind::Finished, {}});
	const std::size_t start = EncodeStart(SampleHeader()).size();
	std::size_t lastFrames = 0;
	for (std::size_t cut = start; cut < whole.size(); ++cut) {
		const Replay replay = Read(std::string_view(whole).substr(0, cut));
		CHECK(EndedEarly(replay));
		// Whatever was read is the recording's own beginning, in whole batches, the checkpoints within them.
		CHECK((replay.frames.size() % 30 == 0 || replay.frames.size() == frames.size()));
		CHECK(std::equal(replay.frames.begin(), replay.frames.end(), frames.begin()));
		CHECK(replay.frames.size() >= lastFrames);
		lastFrames = replay.frames.size();
		for (const Checkpoint& checkpoint : replay.checkpoints) CHECK(static_cast<std::size_t>(checkpoint.frame) <= replay.frames.size());
		// A cut inside a record says so; a cut between two records reads to the end of the bytes.
		if (!replay.stopped.empty()) CHECK(replay.stopped.find("ends inside a record") != std::string::npos);
	}
	CHECK(lastFrames == frames.size()); // every frame is in before the end record is
}

TEST_CASE("a file cut inside its first bytes or its header is not a replay")
{
	const std::string start = EncodeStart(SampleHeader());
	for (std::size_t cut = 0; cut < start.size(); ++cut) {
		Replay replay;
		std::string error;
		CHECK(!Decode(std::string_view(start).substr(0, cut), &replay, &error));
		CHECK(!error.empty());
	}
}

TEST_CASE("a damaged record ends the reading there")
{
	const std::vector<FrameRecord> frames = SampleFrames(90);
	std::string file = EncodeStart(SampleHeader()) + EncodeSession(kSession) + EncodeFrames(0, std::span(frames).first(30));
	const std::size_t damagedAt = file.size();
	file += EncodeFrames(30, std::span(frames).subspan(30, 30)) + EncodeFrames(60, std::span(frames).subspan(60, 30));
	file[damagedAt + 15] ^= 0x01; // a pad word of the second batch's first run: its CRC no longer matches
	const Replay replay = Read(file);
	CHECK(replay.frames.size() == 30);
	CHECK(replay.stopped.find("damaged") != std::string::npos);
	CHECK(EndedEarly(replay));
}

TEST_CASE("records out of order end the reading")
{
	const std::vector<FrameRecord> frames = SampleFrames(60);
	const std::string start = EncodeStart(SampleHeader());
	SUBCASE("frames that do not go on from the batch before")
	{
		const Replay replay = Read(start + EncodeFrames(0, std::span(frames).first(30)) + EncodeFrames(31, std::span(frames).subspan(31, 29)));
		CHECK(replay.frames.size() == 30);
		CHECK(!replay.stopped.empty());
	}
	SUBCASE("a session after a frame")
	{
		const Replay replay = Read(start + EncodeFrames(0, std::span(frames).first(30)) + EncodeSession(kSession));
		CHECK(!replay.session);
		CHECK(!replay.stopped.empty());
	}
	SUBCASE("a checkpoint past the frames")
	{
		const std::vector<Checkpoint> early = {{60, 1}};
		const Replay replay = Read(start + EncodeFrames(0, std::span(frames).first(30)) + EncodeCheckpoints(early));
		CHECK(replay.checkpoints.empty());
		CHECK(!replay.stopped.empty());
	}
	SUBCASE("anything after the end")
	{
		const Replay replay = Read(start + EncodeFrames(0, std::span(frames).first(30)) + EncodeEnd({EndKind::Left, {}}) +
			EncodeFrames(30, std::span(frames).subspan(30, 30)));
		CHECK(replay.frames.size() == 30);
		REQUIRE(replay.end);
		CHECK(replay.end->kind == EndKind::Left);
		CHECK(!replay.stopped.empty());
	}
}

TEST_CASE("an end that is not Finished is ended early, with its reason")
{
	const std::vector<FrameRecord> frames = SampleFrames(60);
	const Replay replay = Read(WholeFile(frames, {}, {EndKind::Failed, "the other machine stopped answering"}));
	REQUIRE(replay.end);
	CHECK(replay.end->why == "the other machine stopped answering");
	CHECK(EndedEarly(replay));
}

TEST_CASE("a record of a kind this build does not know is skipped")
{
	const std::vector<FrameRecord> frames = SampleFrames(30);
	// Kind 99, two payload bytes, then its CRC: built by hand as a later build would write it.
	std::string unknown("\x63\x02\x00\x00\x00\xAB\xCD", 7);
	WithCrc(unknown);
	const Replay replay = Read(EncodeStart(SampleHeader()) + unknown + EncodeFrames(0, frames) + EncodeEnd({EndKind::Finished, {}}));
	CHECK(replay.frames.size() == 30);
	CHECK(replay.stopped.empty());
}

TEST_CASE("a format-1 file reads: its runs end after the pad words, with no decisions")
{
	std::string file = EncodeStart(SampleHeader());
	file[8] = 1; // Beta 17's format, whose runs carry no decisions byte (ReplayFile.cxx's kOriginalFormat)
	// A frames record as Beta 17 wrote it, built by hand: kind 3, length 18, first frame 0, one run of two
	// frames alike, each machine's two pad words little-endian (1 and 2, then 3 and 4), and no decisions byte.
	std::string record("\x03"              // kind: frames
					   "\x12\x00\x00\x00"  // length: 18
					   "\x00\x00\x00\x00"  // first frame: 0
					   "\x01\x00\x00\x00"  // runs: 1
					   "\x02\x00"          // count: two frames alike
					   "\x01\x00\x02\x00"  // machine 1's pads: 1, 2
					   "\x03\x00\x04\x00", // machine 2's pads: 3, 4
					   23);
	WithCrc(record);
	const Replay replay = Read(file + record);
	REQUIRE(replay.frames.size() == 2);
	CHECK(replay.frames[0] == replay.frames[1]);
	CHECK(replay.frames[0].inputs.machine[0].pad[0] == 1);
	CHECK(replay.frames[0].inputs.machine[0].pad[1] == 2);
	CHECK(replay.frames[1].inputs.machine[1].pad[0] == 3);
	CHECK(replay.frames[1].inputs.machine[1].pad[1] == 4);
	CHECK(!replay.frames[0].decisions.introSkip);
	CHECK(replay.frames[0].decisions.rematch == sf4e::rematch::Win::Run);
	CHECK(replay.stopped.empty());
	SUBCASE("a valid CRC cannot rescue an incomplete run")
	{
		record.resize(record.size() - sizeof(std::uint32_t) - 1); // remove CRC and the last pad byte
		record[1] = 17;
		WithCrc(record);
		const Replay truncated = Read(file + record);
		CHECK(truncated.frames.empty());
		CHECK(truncated.stopped.find("frames record") != std::string::npos);
	}
}

TEST_CASE("what is not a replay this build reads is refused")
{
	Replay replay;
	std::string error;
	CHECK(!Decode("not a replay at all", &replay, &error));
	std::string file = EncodeStart(SampleHeader());
	file[8] = 4; // a later build's format
	CHECK(!Decode(file, &replay, &error));
	CHECK(error.find("format 4") != std::string::npos);
	file[8] = 2; // a format-2 file carries prompt words, which this build does not read
	CHECK(!Decode(file, &replay, &error));
	CHECK(error.find("format 2") != std::string::npos);
	SUBCASE("this build's format is read")
	{
		Replay current;
		CHECK(Decode(EncodeStart(SampleHeader()), &current, &error));
		CHECK(current.stopped.empty());
	}
	SUBCASE("a header missing a field")
	{
		std::string json = HeaderJson(SampleHeader());
		const std::size_t seed = json.find("\"seed\"");
		REQUIRE(seed != std::string::npos);
		json.replace(seed, 6, "\"sead\"");
		Header header;
		CHECK(!HeaderFromJson(json, &header));
	}
	SUBCASE("a fighter without a voice reads as the character's own")
	{
		std::string json = HeaderJson(SampleHeader());
		const std::size_t voice = json.find("\"voice\":");
		REQUIRE(voice != std::string::npos);
		REQUIRE(json[voice - 1] == ',');
		// The JSON's keys are sorted, so the first voice is side 1's partner's ("partner" before "point").
		json.erase(voice - 1, 10); // the comma, "voice": and its one-digit value
		Header header;
		CHECK(HeaderFromJson(json, &header));
		CHECK(header.launch.teams[0].partner.voice == sfxt::game::Voice::Default);
		CHECK(header.launch.teams[0].point.voice == sfxt::game::Voice::Japanese);
	}
	SUBCASE("a fighter's voice the game does not have is refused")
	{
		std::string json = HeaderJson(SampleHeader());
		const std::size_t voice = json.find("\"voice\":");
		REQUIRE(voice != std::string::npos);
		json[voice + 8] = '3';
		Header header;
		CHECK(!HeaderFromJson(json, &header));
	}
}

TEST_CASE("Watch requires matching game data and exe but not an Ember version or rollback layout")
{
	Replay replay;
	replay.header = SampleHeader();
	replay.frames = SampleFrames(60);
	const Copy here = testing::SampleCopy();
	CHECK_FALSE(Unplayable(replay, here));
	const auto refused = [&](void (*change)(Copy&), const char* named) {
		Copy other = here;
		change(other);
		const std::optional<std::string> why = Unplayable(replay, other);
		REQUIRE(why);
		CHECK(why->find(named) != std::string::npos);
	};
	refused([](Copy& c) { c.data = "patch=fix-1.1"; }, "other game data");
	refused([](Copy& c) { c.exe = "steam"; }, "exe");
	Copy laterBuild = here;
	laterBuild.battle = "sfxt-ember-battle-2";
	CHECK_FALSE(Unplayable(replay, laterBuild));
	laterBuild.build = "sfxt/1.0.0-beta.21/fedcba9876543210";
	CHECK_FALSE(Unplayable(replay, laterBuild));
	Replay unnamed = replay;
	unnamed.header.copy.build.clear();
	CHECK_FALSE(Unplayable(unnamed, here));
	Replay empty = replay;
	empty.frames.clear();
	CHECK(Unplayable(empty, here).value_or("").find("no frames") != std::string::npos);
}
