// The replays folder as the Replays screen sees it (src/ember/ReplayFolder.hxx, docs/design/EMBER_REPLAYS.md section 6):
// each file's entry (its date, the points, the room's names, a match of this PC's, Ended early for a file with no clean
// end), the listing newest first with the Keep marks, files that are not replays left out, and Import's copies. On a
// folder the test makes under the temporary folder; no game. The replay viewer uses the same recorded input stream.
#include <doctest/doctest.h>

#include "ReplayFixtures.hxx"
#include "ember/ReplayControls.hxx"
#include "ember/ReplayFolder.hxx"
#include "ember/ReplayInputs.hxx"
#include "ember/ReplayPcm.hxx"
#include "ember/ReplayRender.hxx"
#include "platform/ReplaySets.hxx"

#include "common/ProductIdentity.hxx"
#include "common/ReplayProvenance.hxx"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace replay = sfxt::replay;
using namespace sfxt::replay::testing;
using sfxte::replays::ArchivedReplay;

// A whole match's file: started at `startedAt`, the room's names, the frames, the result and the end (unless `ended` is
// false: the game stopped while it was written).
std::string MatchFile(std::uint64_t startedAt, bool ended = true)
{
	replay::Header header = SampleHeader();
	header.startedAt = startedAt;
	std::string bytes = replay::EncodeStart(header);
	bytes += replay::EncodeSession({0, 2, {"player1", "player2"}});
	const std::vector<sfxt::netplay::FrameRecord> frames = SampleFrames(120);
	bytes += replay::EncodeFrames(0, frames);
	if (!ended) return bytes;
	bytes += replay::EncodeResult({100, 101, 0, {2, 1}});
	bytes += replay::EncodeEnd({replay::EndKind::Finished, {}});
	return bytes;
}

// A folder of its own under the temporary folder, removed with the test.
struct Folder {
	fs::path path;
	explicit Folder(const char* name)
	{
		path = fs::temp_directory_path() / ("sfxt-replays-test-" + std::string(name) + "-" +
		                                    std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
		fs::create_directories(path);
	}
	~Folder()
	{
		std::error_code ignored;
		fs::remove_all(path, ignored);
	}
	fs::path Write(const std::wstring& name, const std::string& bytes) const
	{
		const fs::path file = path / name;
		std::ofstream(file, std::ios::binary) << bytes;
		return file;
	}
};

} // namespace

TEST_CASE("a replay file's entry: its date, the points, the room's names, and Ended early without a clean end")
{
	const std::optional<ArchivedReplay> whole = sfxte::replays::EntryOf(L"C:\\r\\a.sfxtreplay", MatchFile(1764961200));
	REQUIRE(whole);
	CHECK(whole->path == fs::path(L"C:\\r\\a.sfxtreplay"));
	CHECK(whole->time == 1764961200);
	CHECK(whole->label == sf4e::replayfiles::ReplayDateLabel(1764961200));
	CHECK(whole->fighters[0] == SampleHeader().teams[0].point);
	CHECK(whole->fighters[1] == SampleHeader().teams[1].point);
	CHECK(whole->partners[0] == SampleHeader().teams[0].partner);
	CHECK(whole->partners[1] == SampleHeader().teams[1].partner);
	CHECK(whole->names[0] == "player1");
	CHECK(whole->names[1] == "player2");
	CHECK(whole->provenance == sf4e::replayfiles::Provenance::Unknown);
	REQUIRE(whole->summary);
	CHECK(whole->summary->score[0] == 2);
	CHECK(whole->summary->score[1] == 1);
	CHECK(!whole->endedEarly);
	CHECK(!whole->kept);

	const std::optional<ArchivedReplay> cut = sfxte::replays::EntryOf(L"b.sfxtreplay", MatchFile(1764961200, false));
	REQUIRE(cut);
	CHECK(cut->endedEarly);
	// A crash in the middle of a record: whatever was whole still lists, ended early.
	const std::string bytes = MatchFile(1764961200);
	const std::optional<ArchivedReplay> torn = sfxte::replays::EntryOf(L"c.sfxtreplay", std::string_view(bytes).substr(0, bytes.size() - 3));
	REQUIRE(torn);
	CHECK(torn->endedEarly);

	CHECK(!sfxte::replays::EntryOf(L"d.sfxtreplay", "not a replay"));
	CHECK(!sfxte::replays::EntryOf(L"e.sfxtreplay", ""));
}

TEST_CASE("the listing: newest first, the Keep marks, and nothing that is not a replay")
{
	const Folder folder("listing");
	const fs::path older = folder.Write(L"2026-12-05_20-00-00_RYU-KAZ.sfxtreplay", MatchFile(1764961200));
	const fs::path newer = folder.Write(L"2026-12-05_21-00-00_RYU-KAZ.sfxtreplay", MatchFile(1764964800, false));
	folder.Write(L"notes.txt", "a text file");
	folder.Write(L"broken.sfxtreplay", "SFXTREPL but nothing after it");
	fs::create_directories(folder.path / L"sub");
	sfxte::replays::FolderListing listing;

	std::vector<ArchivedReplay> listed = listing.List(folder.path);
	REQUIRE(listed.size() == 2);
	CHECK(listed[0].path == newer);
	CHECK(listed[0].endedEarly);
	CHECK(listed[1].path == older);
	CHECK(!listed[1].endedEarly);
	CHECK_FALSE(listed[1].video);
	folder.Write(L"2026-12-05_20-00-00_RYU-KAZ - Playlist.mp4", "combined video");
	CHECK(listing.List(folder.path).at(1).video);

	sfxte::replays::MarkKept(folder.path, older, true);
	sfxte::replays::MarkKept(folder.path, older, true); // marked once
	listed = listing.List(folder.path);
	CHECK(!listed[0].kept);
	CHECK(listed[1].kept);
	sfxte::replays::MarkKept(folder.path, older, false);
	CHECK(!listing.List(folder.path)[1].kept);

	// The file being recorded grows its end: the next listing reads it again and it is no longer ended early.
	folder.Write(newer.filename().wstring(), MatchFile(1764964800));
	fs::last_write_time(newer, fs::last_write_time(newer) + std::chrono::seconds(1));
	listed = listing.List(folder.path);
	CHECK(!listed[0].endedEarly);

	fs::remove(older);
	CHECK(listing.List(folder.path).size() == 1);
	CHECK(listing.List(folder.path / L"missing").empty());
	CHECK(listing.List({}).empty());
}

TEST_CASE("Import copies a replay into the folder once, keeps a different file of the same name, and refuses anything else")
{
	const Folder from("import-from");
	const Folder to("import-to");
	const fs::path file = from.Write(L"match.sfxtreplay", MatchFile(1764961200));
	CHECK(sfxte::replays::Import(to.path, file) == 1);
	CHECK(fs::exists(to.path / L"match.sfxtreplay"));
	CHECK(sfxte::replays::Import(to.path, file) == 1); // already there: not copied again
	CHECK(!fs::exists(to.path / L"match_2.sfxtreplay"));

	const Folder elsewhere("import-other");
	const fs::path other = elsewhere.Write(L"match.sfxtreplay", MatchFile(1764964800));
	CHECK(sfxte::replays::Import(to.path, other) == 1);
	CHECK(fs::exists(to.path / L"match_2.sfxtreplay"));
	CHECK(sfxte::replays::FolderListing().List(to.path).size() == 2);

	CHECK(sfxte::replays::Import(to.path, from.Write(L"junk.sfxtreplay", "junk")) == 0);
	CHECK(sfxte::replays::Import(to.path, from.Write(L"match.emberreplay", MatchFile(1764961200))) == 0);
	CHECK(sfxte::replays::Import(to.path, from.path / L"missing.sfxtreplay") == 0);
	CHECK(sfxte::replays::FolderListing().List(to.path).size() == 2);
}

TEST_CASE("only a recording bound to local bytes is eligible to share")
{
	using namespace sfxte::replays;
	using sf4e::replayfiles::Provenance;
	Folder source("original"), target("imported");
	const auto file = source.Write(L"match.sfxtreplay", MatchFile(10));
	FolderListing listing;
	CHECK(listing.List(source.path).at(0).provenance == Provenance::Unknown);
	MarkRecorded(file);
	const auto games = listing.List(source.path);
	REQUIRE(games.at(0).provenance == Provenance::Played);
	CHECK(sf4e::platform::replays::NextToArchive(games, 0) == nullptr);
	CHECK(sf4e::platform::replays::NextToArchive(games, 11) == nullptr);
	CHECK(sf4e::platform::replays::NextToArchive(games, 10) == &games.front());
	MarkWatched(source.path, file);
	CHECK(listing.List(source.path).at(0).watched);
	REQUIRE(Import(target.path, file) == 1);
	CHECK(FolderListing().List(target.path).at(0).provenance == Provenance::Unknown);
	MarkSent(source.path, file);
	CHECK(listing.List(source.path).at(0).sent);
	source.Write(L"match.sfxtreplay", MatchFile(10001));
	CHECK(listing.List(source.path).at(0).provenance == Provenance::Unknown);
}

TEST_CASE("the recording receives Atom's stereo mix in order across packet boundaries")
{
	using sf4e::platform::videolink::MixerStream;
	auto stream = std::make_unique<MixerStream>();
	// Leave one frame before wrap, then publish two without a picture.
	stream->written = MixerStream::Capacity - 1;
	stream->consumed = MixerStream::Capacity - 1;
	const float l[]{1, 0}, r[]{0, 1}, c[]{0, 1}, lfe[]{99, 99}, sl[]{1, 0}, sr[]{0, 1};
	const float* planes[]{l, r, c, lfe, sl, sr};
	REQUIRE(sfxte::video::WriteMix(*stream, planes, 2));
	CHECK_FALSE(sfxte::video::WriteMix(*stream, planes, MixerStream::Capacity));
	std::vector<float> drain;
	const auto take = [&](const float* samples, unsigned n) { drain.insert(drain.end(), samples, samples + n * 2); };
	stream->Drain(take);
	stream->Drain(take);
	REQUIRE(drain.size() == 4);
	CHECK((drain[0] > 1.707f && drain[0] < 1.708f));
	CHECK(drain[1] == 0.f);
	CHECK((drain[2] > .707f && drain[2] < .708f));
	CHECK((drain[3] > 2.414f && drain[3] < 2.415f));

	// A stalled picture must not discard audio. Close can be the only drain.
	constexpr unsigned samples = 10 * 48000;
	REQUIRE(stream->Write(samples, [](unsigned i, float* pair) { pair[0] = pair[1] = static_cast<float>(i); }));
	unsigned received = 0;
	stream->Drain([&](const float* block, unsigned frames) {
		CHECK(block[0] == static_cast<float>(received));
		received += frames;
		CHECK(block[2 * frames - 1] == static_cast<float>(received - 1));
	});
	CHECK(received == samples);
}

TEST_CASE("cancelled captures preserve old videos and release a combined batch")
{
	Folder folder("cancel");
	const auto previous = folder.Write(L"match.mp4", "existing");
	sfxte::ReplayRender render;
	const auto source = folder.path / L"match.sfxtreplay";
	render.Begin(source, folder.path, {}, 1);
	render.Tick(true, false, 1);
	REQUIRE(render.Recording());
	render.Cancel();
	render.Tick(false, true, 1);
	CHECK_FALSE(render.Busy());
	CHECK_FALSE(render.Saved());
	CHECK(fs::file_size(previous) == 8);

	render.Begin(source, folder.path, {42, 0, 2}, 2);
	render.Tick(true, false, 1);
	CHECK(render.Recording());
	render.Tick(true, false, 2);
	CHECK(render.Recording()); // rematches do not split combined videos
	render.Cancel();
	render.Tick(false, true, 2);
	CHECK_FALSE(render.Busy());
	for (const auto& item : fs::directory_iterator(folder.path)) CHECK(item.path() == previous);
	render.Begin(source, folder.path, {42, 1, 2}, 1);
	CHECK_FALSE(render.Busy()); // no publishing the second clip alone
	CHECK_FALSE(render.Saved());
}

TEST_CASE("a per-game export waits at a rematch boundary before advancing")
{
	Folder folder("rematch");
	sfxte::ReplayRender render;
	render.Begin(folder.path / L"set.sfxtreplay", folder.path, {}, 2);
	render.Tick(true, false, 1);
	REQUIRE(render.Recording());
	CHECK(render.Output().filename() == L"set - Game 1.mp4");
	render.Tick(true, false, 2);
	CHECK(render.Hold());
	render.Tick(true, false, 2); // no frames were submitted: the first game failed
	CHECK_FALSE(render.Busy());
	CHECK_FALSE(render.Saved());

	render.Begin(folder.path / L"set.sfxtreplay", folder.path, {}, 2);
	render.Tick(true, false, 1);
	render.Tick(true, false, 2);
	REQUIRE(render.Hold());
	CHECK(sf4e::replay::ExportCancellable(render.StageOf()));
	render.Cancel();
	CHECK(render.StageOf() == sf4e::replay::ExportStage::Cancelling);
	render.Tick(true, false, 2);
	CHECK_FALSE(render.Busy());
	CHECK_FALSE(render.Hold());
	CHECK_FALSE(render.Saved());
	CHECK(fs::is_empty(folder.path));
}

TEST_CASE("watching cache keeps only the selected digest and leaves local files alone")
{
	using namespace sfxte::replays;
	Folder folder("watching");
	CHECK(WatchPath(folder.path, "../outside").empty());
	CHECK(WatchPath(folder.path, std::string(64, 'z')).empty());
	const auto a = WatchPath(folder.path, std::string(64, 'a'));
	const auto b = WatchPath(folder.path, std::string(64, 'b'));
	std::ofstream(a) << "a";
	std::ofstream(b) << "b";
	const auto local = folder.Write(L"local.sfxtreplay", MatchFile(100));
	PruneWatching(folder.path, b);
	CHECK_FALSE(fs::exists(a));
	CHECK(fs::exists(b));
	PruneWatching(folder.path, {});
	CHECK_FALSE(fs::exists(b));
	CHECK(fs::exists(local));
}

TEST_CASE("Import replay takes SFxT Ember's replay files")
{
	CHECK(std::string(ember::Product().replayFiles) == "*.sfxtreplay");
	CHECK(std::wstring(L"*") + replay::kExtension == L"*.sfxtreplay");
}

TEST_CASE("the pause menu freezes a playing replay's frames; release resumes them, a paused playback stays paused, and Step plays exactly one frame")
{
	sfxte::ReplayControls c;
	c.Start(1, 1000, {true, true, true, true, true}, false);
	c.Publish(100, true);
	CHECK(!c.Menu());
	CHECK(c.Frames(100, true) == 1); // playing at 1x: one frame per call
	c.ToggleMenu();
	CHECK(c.Menu());
	CHECK(c.Frames(100, true) == 0); // the menu freezes the cadence
	CHECK(c.Frames(300, true) == 0);
	c.ToggleMenu();
	CHECK(!c.Menu());
	CHECK(c.Frames(100, true) == 1); // release resumes
	// A pause left on stays on through the menu: the menu suspends cadence, not the pause.
	c.Apply(sf4e::replaytransport::Command::TogglePause, sf4e::replaytransport::Device::Keyboard);
	c.Publish(100, true);
	CHECK(c.View().paused);
	c.ToggleMenu();
	CHECK(c.Frames(100, true) == 0);
	c.ToggleMenu();
	c.Publish(100, true);
	CHECK(c.View().paused); // the pause is still on after the menu
	CHECK(c.Frames(100, true) == 0);
	// Step pauses a playing replay; paused, it queues one frame.
	c.Apply(sf4e::replaytransport::Command::Step, sf4e::replaytransport::Device::Keyboard);
	CHECK(c.Frames(100, true) == 1); // the queued frame plays
	CHECK(c.Frames(100, true) == 0); // and exactly one: nothing else waits
	// Slower halves the cadence, and again quarters it.
	c.Apply(sf4e::replaytransport::Command::TogglePause, sf4e::replaytransport::Device::Keyboard); // play on
	c.Apply(sf4e::replaytransport::Command::Slower, sf4e::replaytransport::Device::Keyboard);
	c.Publish(100, true);
	CHECK(c.View().divisor == 2);
	CHECK(c.Frames(100, true) == 1); // one frame in two calls
	CHECK(c.Frames(100, true) == 0);
	c.Apply(sf4e::replaytransport::Command::Slower, sf4e::replaytransport::Device::Keyboard);
	c.Publish(100, true);
	CHECK(c.View().divisor == 4);
	CHECK(c.Frames(100, true) == 1); // one frame in four calls
	CHECK(c.Frames(100, true) == 0);
	CHECK(c.Frames(100, true) == 0);
	CHECK(c.Frames(100, true) == 0);
}

TEST_CASE("menu frame selection closes the menu and holds the chosen frame")
{
	sfxte::ReplayControls c;
	c.Start(1, 200, {true, true, true, true, true}, false);
	c.Publish(100, true);
	c.ToggleMenu();
	SUBCASE("timeline clicks clamp at the last playable frame") {
		c.SeekTo(200);
		CHECK(!c.Menu());
		CHECK(c.Frames(196, true) == 3);
		CHECK(c.Frames(199, true) == 0);
	}
	SUBCASE("stepping from the menu advances even if the replay was playing") {
		c.Apply(sf4e::replaytransport::Command::Step, sf4e::replaytransport::Device::Keyboard);
		c.ToggleMenu();
		CHECK(c.Frames(100, true) == 1);
		CHECK(c.Frames(101, true) == 0);
	}
}

TEST_CASE("replay menu keeps the playhead and a missing seek stays paused in this fight")
{
	using namespace sf4e::replaytransport;
	sfxte::ReplayControls c;
	c.Start(1, 2000, {true, true, true, true, true}, false);
	for (int frame = 747; frame < 810; ++frame) c.ObserveInput(frame);
	c.Publish(810, true);
	c.ToggleMenu();
	CHECK(c.Frames(810, true) == 0);
	c.ToggleMenu();
	CHECK_FALSE(c.TakeRestore());
	CHECK(c.Frames(810, true) == 1);
	c.Apply(Command::Restart, Device::Keyboard);
	CHECK(c.TakeRestore() == 747);
	CHECK(c.CancelRestore() == sfxte::ReplayControls::RestoreKind::Seek);
	CHECK_FALSE(c.TakeRestore());
	CHECK(c.Frames(810, true) == 0);
	c.Apply(Command::Step, Device::Keyboard);
	CHECK(c.Frames(810, true) == 1);
}

TEST_CASE("a forward seek lands exactly on its target without running past it; a step back lands paused and its restore is taken once")
{
	sfxte::ReplayControls c;
	c.Start(1, 1000, {true, true, true, true, true}, false);
	c.Publish(100, true);
	c.Apply(sf4e::replaytransport::Command::JumpForward, sf4e::replaytransport::Device::Keyboard);
	c.Publish(100, true);
	CHECK(c.View().seek.seeking);
	int cursor = 100;
	while (c.View().seek.seeking && cursor < 400) {
		const int frames = c.Frames(cursor, true);
		REQUIRE(frames > 0);
		CHECK(frames <= static_cast<int>(sf4e::replaytransport::kMostSeekFrames));
		CHECK(cursor + frames <= 400);      // the seek never runs past its target
		cursor += frames;
		c.Publish(cursor, true);
	}
	CHECK(cursor == 400); // five seconds on from 100, landed exactly
	CHECK(c.Frames(400, true) == 1); // at the target the seek lands and the replay plays on
	c.Publish(400, true);
	CHECK(!c.View().seek.seeking); // it has landed
	CHECK(c.View().seek.seeks == 1);
	// A step back lands paused, and its restore is taken once.
	c.Apply(sf4e::replaytransport::Command::StepBack, sf4e::replaytransport::Device::Keyboard);
	c.Publish(400, true);
	CHECK(c.View().seek.seeking);
	CHECK(c.TakeRestore() == 399);
	CHECK(!c.TakeRestore()); // once
	CHECK(c.Frames(399, true) == 0); // it lands paused
}

TEST_CASE("replay lanes keep playable neutral frames but not the intro or the previous fight")
{
	sfxte::replays::FightHistory history;
	for (unsigned frame : {4u, 5u, 6u, 7u, 10u, 11u, 12u}) history.Played(frame);
	history.Played(5); // rewind into the first fight
	CHECK(history.First(4) == 4);
	CHECK(history.First(8) == 4);
	CHECK(history.First(9) == 9);
	CHECK(history.First(6) == 4);
	CHECK(history.First(13) == 10);

	using namespace sf4e::replaylane;
	using sf4e::replayinputs::LP;
	Lanes lanes;
	lanes.rounds[0].push_back({{0, 7, LP}, {7, 5, 0}, {12, 1, LP}});
	Row rows[kRows];
	CHECK(Rows(lanes, 0, 0, 8, rows, kRows, history.First(9)) == 0);
	REQUIRE(Rows(lanes, 0, 0, 12, rows, kRows, history.First(13)) == 2);
	CHECK(rows[0].frames == 1);
	CHECK(rows[1].frames == 2);
}

TEST_CASE("menu seeking keeps the standard opponent button without stealing the D-pad")
{
	using namespace sf4e::replaytransport;
	sfxte::ReplayControls c;
	c.Start(1, 2000, {true, true, true, true, true}, false);
	const auto& offer = c.View().offer;
	CHECK(offer.seek);
	ReplayPad pad;
	Command commands[kMostPadCommands];
	pad.Reset(0);
	REQUIRE(pad.Sample(sf4e::input::xinput::DPadUp, 1., PadMode::Transport, offer, commands) == 1);
	CHECK(commands[0] == Command::TakeoverOther);
	CHECK(pad.Sample(sf4e::input::xinput::DPadDown, 2., PadMode::Transport, offer, commands) == 0);
}

TEST_CASE("P2's takeover plays the local pad for P2 and leaves P1's recorded; Retry restores from the anchor")
{
	sfxte::ReplayControls c;
	c.Start(1, 1000, {true, true, true, true, true}, false);
	c.Publish(100, true);
	CHECK(c.Frames(100, true) == 1); // the fight is on; the moment is kept here (anchor 100)
	c.Apply(sf4e::replaytransport::Command::TakeoverSecondary, sf4e::replaytransport::Device::Keyboard);
	c.Publish(100, true);
	CHECK(c.View().takeover == sf4e::takeover::Phase::Playing);
	CHECK(c.View().plan.side == 1);
	sfxt::netplay::FrameRecord record;
	record.inputs.machine[0].pad[0] = 0x200; // P1's recorded word
	record.inputs.machine[1].pad[0] = 0x800; // P2's recorded word
	sfxt::netplay::SfxtInput local;
	local.pad[0] = 0x400;
	c.Facing(true);
	c.Drive(record, local);
	CHECK(record.inputs.machine[1].pad[0] == 0x400); // P2 plays the local pad
	CHECK(record.inputs.machine[0].pad[0] == 0x200); // P1's recorded word stands
	// Retry goes back to the anchor; the lead-in plays the file, not the player's pad.
	c.Publish(160, true);
	c.Apply(sf4e::replaytransport::Command::TakeoverPrimary, sf4e::replaytransport::Device::Keyboard);
	REQUIRE(c.TakeRestore() == 100);
	CHECK(c.FollowingFile());
	CHECK(c.Frames(99, true) == 1);
	CHECK(c.Frames(100, true) == 1);
	c.Publish(100, true);
	CHECK(c.View().takeover == sf4e::takeover::Phase::Playing);
	sfxt::netplay::FrameRecord again;
	again.inputs.machine[0].pad[0] = 0x200;
	again.inputs.machine[1].pad[0] = 0x800;
	c.Drive(again, local);
	CHECK(again.inputs.machine[1].pad[0] == 0x400); // the local pad still plays P2's side
	CHECK(again.inputs.machine[0].pad[0] == 0x200); // P1's recorded word stands
}

TEST_CASE("a new round starts its own loop instead of seeking to an expired mark")
{
	using namespace sf4e::replaytransport;
	sfxte::ReplayControls c;
	c.Start(1, 200, {true, true, true, true, true}, false);
	c.ObserveInput(19);
	c.Publish(20, true);
	c.Apply(Command::Loop, Device::Keyboard);
	c.ObserveInput(20);
	SUBCASE("only A was marked") {
		c.Publish(21, true);
		CHECK(c.View().seek.loop == LoopPhase::MarkedA);
	}
	SUBCASE("a forward seek left an active loop") {
		c.Publish(21, true);
		c.Apply(Command::Loop, Device::Keyboard);
		c.ToggleMenu();
		c.SeekTo(71);
		c.Apply(Command::TogglePause, Device::Keyboard);
		c.Publish(21, true);
		CHECK(c.View().seek.loop == LoopPhase::Looping);
		CHECK(c.Frames(21, true) > 0);
	}
	c.ObserveInput(70); // round reset; the original battle mementos are gone
	c.Publish(71, true);
	CHECK(c.View().seek.loop == LoopPhase::Off);
	CHECK(c.Frames(71, true) == 1);
	c.Apply(Command::Loop, Device::Keyboard);
	CHECK(c.Frames(71, true) == 1);
	CHECK_FALSE(c.TakeRestore());
	c.ObserveInput(71);
	c.Publish(72, true);
	c.Apply(Command::Loop, Device::Keyboard);
	CHECK(c.Frames(72, true) == 0);
	CHECK(c.TakeRestore() == 71);
}

TEST_CASE("a paused A-B loop holds B for inspection until play resumes")
{
	using namespace sf4e::replaytransport;
	sfxte::ReplayControls c;
	c.Start(1, 200, {true, true, true, true, true}, false);
	c.Publish(20, true);
	c.Apply(Command::Loop, Device::Keyboard);
	c.Publish(40, true);
	c.Apply(Command::TogglePause, Device::Keyboard);
	c.Apply(Command::Loop, Device::Keyboard);
	CHECK(c.Frames(40, true) == 0);
	CHECK(!c.TakeRestore());
	c.Apply(Command::TogglePause, Device::Keyboard);
	CHECK(c.Frames(40, true) == 0);
	CHECK(c.TakeRestore() == 20);
}

TEST_CASE("RecordedInputs coalesces a replay's frames into runs of the same inputs")
{
	sfxt::replay::Replay replay;
	replay.header = SampleHeader();
	CHECK(sfxte::replays::RecordedInputs(replay).rounds.empty());
	for (int frame = 0; frame < 3; ++frame) {
		sfxt::netplay::FrameRecord& record = replay.frames.emplace_back();
		record.inputs.machine[0].pad[0] = frame < 2 ? sfxt::netplay::kHp : sfxt::netplay::kHk;
	}
	const sf4e::replayinputs::Match match = sfxte::replays::RecordedInputs(replay);
	REQUIRE(match.rounds.size() == 1);
	const sf4e::replayinputs::Round& round = match.rounds.front();
	REQUIRE(round.runs.size() == 2);
	CHECK(round.frames == 3);
	CHECK(round.runs[0].frames == 2);
	CHECK(round.runs[0].inputs[0] == sf4e::replayinputs::HP);
	CHECK(round.runs[0].inputs[1] == 0);
	CHECK(round.runs[1].frames == 1);
	CHECK(round.runs[1].inputs[0] == sf4e::replayinputs::HK);
	CHECK(round.runs[1].inputs[1] == 0); // empty input
}
