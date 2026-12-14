#pragma once

// The replays folder (docs/design/EMBER_REPLAYS.md section 6): <data folder>\replays, where ReplayRecording writes each
// room match's file, ReplayPlayback reads one back, and the Replays screen lists them (SfxtReplays). What a file says to
// the screen, read bounded; the listing with the player's Keep marks (kept.txt beside the files, in the library's notes
// format: platform/ReplayNotes.hxx); and a replay file the player hands over (Import), taken in beside them. Only the
// folder itself is listed: Ember writes no subfolders there. Plain files and the library's replay types, no game state.

#include "battle/ReplayFile.hxx"

#include "platform/ReplayFiles.hxx"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sfxte::replays {

using sf4e::platform::replays::ArchivedReplay;

// More than any replay holds: replay::kMostFrames of frames that change every frame, with the header and the checkpoints.
constexpr std::size_t kMostFileBytes = std::size_t{64} << 20;

// `dataDir`\replays; empty for an empty `dataDir` (no data folder: nothing is recorded or listed).
std::filesystem::path FolderOf(const std::filesystem::path& dataDir);

// The file's bytes, or nothing (*why says why, as a player reads it). Bounded by kMostFileBytes. Any thread.
std::optional<std::string> ReadFile(const std::filesystem::path& path, std::string* why);

// The Replays screen's entry for the replay file `bytes` read at `path`: its date (the launch's), each side's point
// fighter, the names the room gave and whether it ended early. Bytes alone never prove this PC played it.
// Nothing for bytes that are not a replay this build reads. Pure.
std::optional<ArchivedReplay> EntryOf(const std::filesystem::path& path, std::string_view bytes);

// The listing of one folder, kept by the thread that lists (SfxtReplays' lister): a file is read and decoded again only
// when its size or its time changed, so a listing every two seconds reads only the file being recorded.
class FolderListing {
public:
	// Every replay file in `folder`, newest first, with the Keep marks. Files that cannot be read now, or are not
	// replays, are left out until they can be.
	std::vector<ArchivedReplay> List(const std::filesystem::path& folder);

private:
	struct Seen {
		std::uintmax_t size = 0;
		std::filesystem::file_time_type written{};
		std::optional<ArchivedReplay> entry;
	};
	std::unordered_map<std::wstring, Seen> seen_;
};

// The writer binds a completed local match to the exact bytes it closed. Imported files have no such mark.
void MarkRecorded(const std::filesystem::path& file);
void MarkWatched(const std::filesystem::path& folder, const std::filesystem::path& file);
void MarkSent(const std::filesystem::path& folder, const std::filesystem::path& file);
std::filesystem::path WatchPath(const std::filesystem::path& folder, const std::string& digest);
void PruneWatching(const std::filesystem::path& folder, const std::filesystem::path& keep);

// The player's Keep mark on `file` (in `folder`) put on or taken off. Game thread (the runtime's Keep request).
void MarkKept(const std::filesystem::path& folder, const std::filesystem::path& file, bool kept);

// Takes the replay file `file` into `folder`: 1 when the folder holds it now (copied, or the same bytes already there
// under its name), 0 when it is not a replay this build reads or cannot be written. A different file of the same name
// is kept: the new one gets a free name beside it. Game thread (the runtime's import queue, one file a tick).
std::size_t Import(const std::filesystem::path& folder, const std::filesystem::path& file);

} // namespace sfxte::replays
