#pragma once
// SF4 Ember's Online Play settings kept on disk for SFxT Ember (SETTINGS, BUILD_PLAN EMBER-UI "Not yet"): the player's
// preferences as the shell edits them (sf4e::netplay::PlayerPreferences: the name, the input delay row, Create's
// Public default and the room defaults, the controller interface's prompts, mappings and layouts, the interface and
// room board layout) and the last room code joined, in one file under the data dir the launcher sets (I11
// SFXT_DATA_DIR, %APPDATA%\sfxt by default, so one per Windows user):
//
//   <data dir>\ember-settings.json   {"version": 1, "player": {...}, "lastRoom": "<code>", "hostedRooms": ["<code>", ...]}
//
// "player" holds SF4 Ember's own keys, written and read with SF4 Ember's helpers (netplay/*Json.hxx,
// RoomPreferences.hxx, ButtonLayoutJson.hxx; the same names as SF4 Ember's settings.json), so a key means what it
// means there. A save replaces the file in one step (SF4 Ember's json_file::Publish: a new file, flushed, then moved
// over the old one), so a crash leaves the old file or the new one. A file that cannot be used (unreadable, not JSON,
// another version, a value SF4 Ember's checks refuse) gives the defaults and says why, once, for the log; it is kept
// as ember-settings.json.bad before the next save replaces it.
//
// Pure but for the file calls: the unit test (tests/ui/ember_settings_test.cxx) runs it on a folder of its own; the
// sidecar (RoomLink.cxx) loads it once and saves through Writer, off the drawing thread.
#include "../room/RoomModel.hxx"

#include <netplay/PlayerPreferences.hxx>
#include <nlohmann/json.hpp>

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace sfxt::ember::settings {

constexpr int kVersion = 1;
constexpr const wchar_t* kFileName = L"ember-settings.json";
constexpr const wchar_t* kBadFileName = L"ember-settings.json.bad";
// The last room code kept: the sidecar's ticket buffer holds 511 characters (NativeRoom.cxx kMaxCode).
constexpr std::size_t kMaxRoomCode = 511;

struct Saved {
	sf4e::netplay::PlayerPreferences preferences;
	// The last room this player joined by code (Join, a public room's code), offered again on Join; empty for none.
	std::string lastRoom;
	// B165: the codes of the last rooms this PC hosted (native::Room::kHostedKept), which Join warns about. Optional in
	// the file: a file without it (Beta 13) reads as none, and Beta 13 ignores it.
	std::vector<std::string> hostedRooms;
	bool operator==(const Saved& o) const;
	bool operator!=(const Saved& o) const { return !(*this == o); }
};

// The file's document, and back over `defaults`: the defaults for every key the file does not have; nullopt and
// `why` when the document cannot be used as a whole (another version, a value of the wrong type or out of range).
nlohmann::json ToJson(const Saved& saved);
std::optional<Saved> FromJson(const nlohmann::json& document, const Saved& defaults, std::string& why);

struct Loaded {
	enum class Status { Read, Missing, Defaults } status = Status::Missing;
	Saved saved;
	// Defaults: why the file was not used; Read: what of it was skipped (hostedRooms), else empty. For the log.
	std::string why;
};
// The file in `directory` over `defaults`. Missing is a first start (no file yet); Defaults is a file that could not
// be used, which is moved aside to kBadFileName (replacing an older one), so the next save does not lose it unseen.
Loaded Load(const std::filesystem::path& directory, const Saved& defaults);
// Writes the file in one step; false and `error` when it could not.
bool Save(const std::filesystem::path& directory, const Saved& saved, std::string& error);
// The player's Faster display (PlayerPreferences::fasterDisplay) as the file in `directory` has it: DllMain asks before
// the game reads its render-thread flag, long before LoadSettings. Read only: a file that cannot be used is left where
// it is (Load moves it aside later and logs why) and gives the default, on, as does a missing one or an empty
// `directory` (no data dir). Never throws: DllMain calls it.
bool ReadFasterDisplay(const std::filesystem::path& directory) noexcept;

// What the room plays this player's choice at (I12 `ready <delay>`): 0 for Auto, else the chosen frames. The room's
// smallest fixed delay is 1 (its 0 is Auto), so SF4 Ember's fixed 0 plays at 1; its largest (5) fits the room's 8.
int RoomDelay(const sf4e::netplay::PlayerPreferences& preferences);

// Saves on a thread of its own, the newest settings only: Queue never waits for the disk. Status says how the last
// write went. Stop (and the destructor) writes what is still queued, then ends the thread.
class Writer {
public:
	explicit Writer(std::filesystem::path directory);
	~Writer();
	Writer(const Writer&) = delete;
	Writer& operator=(const Writer&) = delete;

	void Queue(const Saved& saved);
	// Waits until every queued save was written (the tests; the sidecar never waits).
	void Flush();
	void Stop();
	struct Status {
		std::uint64_t written = 0; // saves written so far
		std::string error;         // the last write's error, empty when it was written
	};
	Status GetStatus();

private:
	void Run();

	std::filesystem::path directory_;
	std::mutex mutex_;
	std::condition_variable wake_, idle_;
	std::optional<Saved> pending_;
	bool writing_ = false, stopping_ = false;
	Status status_;
	std::thread thread_;
};

} // namespace sfxt::ember::settings
