// The replays folder (ReplayFolder.hxx).
#include "ember/ReplayFolder.hxx"
#include "ember/ReplayVideo.hxx"

#include "common/BoundedRead.hxx"
#include "common/CoordinationBytes.hxx"
#include "common/ReplayProvenance.hxx"
#include "platform/DurableFile.hxx"
#include "platform/ReplayNotes.hxx"
#include "platform/Utf8.hxx"
#include "sfxt/Sfxt.hxx"

#include <algorithm>
#include <system_error>
#include <unordered_set>
#include <utility>

namespace sfxte::replays {

namespace {

namespace fs = std::filesystem;
namespace notes = sf4e::platform::replays::notes;
using sf4e::durable::ReadStatus;

constexpr const wchar_t* kKeptList = L"kept.txt";
constexpr const wchar_t* kSentList = L"sent.txt";
constexpr const wchar_t* kWatchedList = L"watched.txt";
constexpr const wchar_t* kRecordedList = L"recorded.txt";
// Names tried beside a taken one before an import gives up: "<stem>_2" .. "<stem>_99".
constexpr int kMostCopies = 99;

bool IsReplayFile(const fs::path& path)
{
	return path.extension() == sfxt::replay::kExtension;
}

// The names a mark list holds; none when it is missing or cannot be read (a Keep mark only adds a tag).
std::unordered_set<std::string> ReadMarks(const fs::path& list)
{
	const sf4e::durable::ReadResult read = sf4e::durable::ReadBounded(list, notes::kMostBytes);
	return read.status == ReadStatus::Read ? notes::Parse(read.bytes) : std::unordered_set<std::string>{};
}

std::string NameOf(const fs::path& file)
{
	return sf4e::platform::WideToUtf8(file.filename().wstring());
}

} // namespace

fs::path FolderOf(const fs::path& dataDir)
{
	return dataDir.empty() ? fs::path() : dataDir / L"replays";
}

std::optional<std::string> ReadFile(const fs::path& path, std::string* why)
{
	sf4e::durable::ReadResult read = sf4e::durable::ReadBounded(path, kMostFileBytes);
	switch (read.status) {
	case ReadStatus::Read: return std::string(read.bytes.begin(), read.bytes.end());
	case ReadStatus::Missing: *why = "the file is not there any more"; break;
	case ReadStatus::TooLarge: *why = "the file is larger than any replay"; break;
	case ReadStatus::CannotOpen:
	case ReadStatus::CannotRead: *why = "the file cannot be read"; break;
	}
	return std::nullopt;
}

std::optional<ArchivedReplay> EntryOf(const fs::path& path, std::string_view bytes)
{
	sfxt::replay::Replay replay;
	std::string error;
	if (!sfxt::replay::Decode(bytes, &replay, &error)) return std::nullopt;
	ArchivedReplay entry;
	entry.path = path;
	entry.time = replay.header.startedAt;
	entry.label = sf4e::replayfiles::ReplayDateLabel(entry.time);
	for (std::size_t side = 0; side < 2; ++side) {
		entry.fighters[side] = replay.header.teams[side].point;
		entry.partners[side] = replay.header.teams[side].partner;
		if (replay.session) entry.names[side] = replay.session->names[side];
	}
	entry.endedEarly = sfxt::replay::EndedEarly(replay);
	if (replay.session) {
		if (!replay.session->side) entry.provenance = sf4e::replayfiles::Provenance::Spectated;
		else if (!entry.endedEarly) entry.source.emplace(ArchivedReplay::RecordedSource{{}, *replay.session->side});
	}
	if (!replay.games.empty()) {
		auto& summary = entry.summary.emplace();
		for (int side = 0; side < 2; ++side) summary.players[side].fighter = entry.fighters[side];
		summary.frames = static_cast<std::uint32_t>(replay.frames.size());
		for (const auto& game : replay.games) {
			summary.rounds += game.roundsWon[0] + game.roundsWon[1];
			if (replay.games.size() == 1) {
				summary.score[0] = game.roundsWon[0];
				summary.score[1] = game.roundsWon[1];
			} else if (game.winnerSide >= 0) ++summary.score[game.winnerSide];
		}
		summary.scored = true;
	}
	return entry;
}

std::vector<ArchivedReplay> FolderListing::List(const fs::path& folder)
{
	std::vector<ArchivedReplay> listed;
	if (folder.empty()) return listed;
	const std::unordered_set<std::string> kept = ReadMarks(folder / kKeptList);
	const auto recorded = ReadMarks(folder / kRecordedList);
	const auto sent = ReadMarks(folder / kSentList);
	const auto watched = ReadMarks(folder / kWatchedList);
	std::unordered_map<std::wstring, Seen> seen;
	std::error_code error;
	for (fs::directory_iterator at(folder, error), end; !error && at != end; at.increment(error)) {
		const fs::path& path = at->path();
		std::error_code stat;
		if (!IsReplayFile(path) || !at->is_regular_file(stat)) continue;
		const std::uintmax_t size = at->file_size(stat);
		const fs::file_time_type written = at->last_write_time(stat);
		if (stat) continue;
		Seen now{size, written, std::nullopt};
		const auto before = seen_.find(path.wstring());
		if (before != seen_.end() && before->second.size == size && before->second.written == written) {
			now.entry = std::move(before->second.entry);
		} else {
			std::string why;
			if (const auto bytes = ReadFile(path, &why)) {
				now.entry = EntryOf(path, *bytes);
				if (now.entry && now.entry->source) now.entry->source->digest = sf4e::coordination::Sha256(*bytes);
			}
		}
		if (now.entry) {
			ArchivedReplay entry = *now.entry;
			const auto name = NameOf(path);
			entry.kept = kept.contains(name);
			entry.sent = sent.contains(name);
			entry.watched = watched.contains(name);
			if (entry.source && recorded.contains(entry.source->digest + " " + name))
				entry.provenance = sf4e::replayfiles::Provenance::Played;
			else entry.source.reset();
			const auto stem = path.parent_path() / path.stem();
			entry.video = fs::is_regular_file(video::GameFile(stem, 0), stat) ||
			              fs::is_regular_file(video::GameFile(stem, 1), stat) ||
			              fs::is_regular_file(video::PlaylistFile(stem), stat);
			listed.push_back(std::move(entry));
		}
		seen.emplace(path.wstring(), std::move(now));
	}
	seen_ = std::move(seen); // files gone from the folder are forgotten
	std::sort(listed.begin(), listed.end(), [](const ArchivedReplay& a, const ArchivedReplay& b) {
		return a.time != b.time ? a.time > b.time : a.path > b.path;
	});
	return listed;
}

static void Mark(const fs::path& list, const std::string& name, bool kept)
{
	if (list.parent_path().empty()) return;
	const sf4e::durable::ReadResult read = sf4e::durable::ReadBounded(list, notes::kMostBytes);
	if (read.status != ReadStatus::Read && read.status != ReadStatus::Missing) {
		sfxt::Log("replay: %ls cannot be read: the mark on %s is not changed", list.c_str(), name.c_str());
		return;
	}
	std::unordered_set<std::string> names = read.status == ReadStatus::Read ? notes::Parse(read.bytes) : std::unordered_set<std::string>{};
	if (kept ? !names.insert(name).second : names.erase(name) == 0) return; // already so
	std::string text;
	for (const std::string& marked : names) text += marked + '\n';
	if (!notes::Write(list, text)) sfxt::Log("replay: %ls could not be written: the mark on %s is not changed", list.c_str(), name.c_str());
}

void MarkKept(const fs::path& folder, const fs::path& file, bool kept)
{
	Mark(folder / kKeptList, NameOf(file), kept);
}

void MarkWatched(const fs::path& folder, const fs::path& file)
{
	if (file.parent_path() == folder) Mark(folder / kWatchedList, NameOf(file), true);
}

void MarkSent(const fs::path& folder, const fs::path& file)
{
	Mark(folder / kSentList, NameOf(file), true);
}

void MarkRecorded(const fs::path& file)
{
	std::string why;
	if (const auto bytes = ReadFile(file, &why))
		Mark(file.parent_path() / kRecordedList, sf4e::coordination::Sha256(*bytes) + " " + NameOf(file), true);
}

static bool Digest(const std::string& name)
{
	return name.size() == 64 && name.find_first_not_of("0123456789abcdef") == std::string::npos;
}

fs::path WatchPath(const fs::path& folder, const std::string& digest)
{
	if (folder.empty() || !Digest(digest)) return {};
	const auto dir = folder / L"watching";
	std::error_code error;
	fs::create_directories(dir, error);
	return error ? fs::path{} : (dir / digest).replace_extension(sfxt::replay::kExtension);
}

void PruneWatching(const fs::path& folder, const fs::path& keep)
{
	if (folder.empty()) return;
	std::error_code error;
	for (fs::directory_iterator it(folder / L"watching", error), end; !error && it != end; it.increment(error)) {
		const auto& path = it->path();
		if (path != keep && IsReplayFile(path) && Digest(NameOf(path.stem())) && it->is_regular_file(error))
			fs::remove(path, error);
	}
}

std::size_t Import(const fs::path& folder, const fs::path& file)
{
	const std::string name = NameOf(file);
	std::string why;
	const std::optional<std::string> bytes = ReadFile(file, &why);
	if (!bytes || folder.empty() || !IsReplayFile(file) || !EntryOf(file, *bytes)) {
		sfxt::Log("replay: %s was not imported: %s", name.c_str(), bytes ? "it is not a replay this build reads" : why.c_str());
		return 0;
	}
	std::error_code error;
	fs::create_directories(folder, error);
	const std::wstring stem = file.stem().wstring();
	for (int copy = 1; copy <= kMostCopies; ++copy) {
		fs::path target = folder / (copy == 1 ? stem : stem + L"_" + std::to_wstring(copy));
		target += sfxt::replay::kExtension;
		std::string held;
		if (const std::optional<std::string> there = ReadFile(target, &held)) {
			if (*there == *bytes) return 1; // the folder holds it already
			continue;
		}
		if (fs::exists(target, error)) continue; // there, but unreadable: never replaced
		if (sf4e::durable::PublishCreateOnly(target, sf4e::durable::PartialPath(target), bytes->data(), bytes->size())) {
			sfxt::Log("replay: imported %s as %s", name.c_str(), NameOf(target).c_str());
			return 1;
		}
	}
	sfxt::Log("replay: %s was not imported: no free name in the replays folder could be written", name.c_str());
	return 0;
}

} // namespace sfxte::replays
