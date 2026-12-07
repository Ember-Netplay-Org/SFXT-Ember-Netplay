// The replays folder as the Replays screen sees it (src/ember/ReplayFolder.hxx, docs/design/EMBER_REPLAYS.md section 6):
// each file's entry (its date, the points, the room's names, a match of this PC's, Ended early for a file with no clean
// end), the listing newest first with the Keep marks, files that are not replays left out, and Import's copies. On a
// folder the test makes under the temporary folder; no game. And Stop watching (SfxtReplays.hxx): when it acts, and the
// shell's asks.
#include <doctest/doctest.h>

#include "ReplayFixtures.hxx"
#include "ember/ReplayFolder.hxx"
#include "ember/SfxtReplays.hxx"

#include "common/ProductIdentity.hxx"
#include "common/ReplayProvenance.hxx"

#include <chrono>
#include <filesystem>
#include <fstream>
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
	CHECK(whole->names[0] == "player1");
	CHECK(whole->names[1] == "player2");
	CHECK(whole->provenance == sf4e::replayfiles::Provenance::Played);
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

TEST_CASE("Import replay takes SFxT Ember's replay files")
{
	CHECK(std::string(ember::Product().replayFiles) == "*.sfxtreplay");
	CHECK(std::wstring(L"*") + replay::kExtension == L"*.sfxtreplay");
}

TEST_CASE("Stop watching acts while a replay's session plays, where the game offers it")
{
	sf4e::replaytransport::View playback;
	playback.session = 3;
	playback.offer.stop = true;
	CHECK(!sfxte::StopActs(playback)); // no replay
	playback.playback = true;
	CHECK(!sfxte::StopActs(playback)); // its Versus still being entered, or its battle gone
	playback.armed = true;
	CHECK(sfxte::StopActs(playback));
	playback.offer.stop = false;
	CHECK(!sfxte::StopActs(playback)); // a game that does not offer it
}

TEST_CASE("A Stop watching ask is taken once, and only for the playback it was asked under")
{
	sfxte::StopAsk asks;
	CHECK(!asks.Take(1)); // nothing asked
	asks.Ask(1);
	CHECK(asks.Take(1));
	CHECK(!asks.Take(1)); // taken once
	asks.Ask(1);
	CHECK(!asks.Take(2)); // asked under the last playback: stale for this one, and dropped
	CHECK(!asks.Take(1));
	asks.Ask(0);
	CHECK(!asks.Take(0)); // no session plays
	asks.Ask(4);
	asks.Ask(5);
	CHECK(asks.Take(5)); // the latest ask stands
}
