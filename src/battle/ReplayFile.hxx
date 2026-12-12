#pragma once

// SFxT Ember's replay file (docs/design/EMBER_REPLAYS.md section 2): one room match as this copy played it, everything
// a playback needs to play it again (the Versus launch both copies made, the seed in it, and the inputs of every frame),
// and the match's confirmed checkpoints to prove that it did. Inputs only: no state is saved.
//
// The file is written as the match is played (ReplayRecorder), so it is a run of whole records, each readable on its
// own; a game that crashes leaves a file that reads up to its last whole record. Layout, little-endian:
//   "SFXTREPL"                 magic, 8 bytes
//   u32 format                 kFormat
//   records, each              u8 kind, u32 n, n bytes of payload, u32 CRC-32 of the kind, n and payload
// The records, in order:
//   Header       exactly one, first: UTF-8 JSON (ReplayHeader.cxx), written as the launch is armed
//   Session      at most one, before any frame: this copy's side, its delay, the room's names for both sides
//   Frames       u32 first frame, u32 runs, each run u16 frames alike: per machine (P1's, P2's) its two pad words, then
//                u8 decisions (bit 0 the intro's skip, bits 1-2 the WIN's rematch answer); the first record starts at
//                frame 0 and each goes on where the one before ended
//   Checkpoints  u32 n, then n of i32 frame, u64 hash: in frame order, each at most the frames recorded before it
//   Result       one per game, in frame order: the result's frame and confirmed input, the winner and the rounds
//   End          at most one, last: how the match ended (EndKind) and why
// A record of a kind this build does not know is skipped, so a later minor addition reads here too.
//
// Decode refuses a file that is not one (another magic or format, no whole header record, a header that does not read).
// Anything after the header that does not read (cut short by a crash, damaged, out of order) ends the reading there:
// what came before it is the replay, and Replay::stopped says why it stopped.

#include "game/VersusLaunch.hxx"
#include "netplay/CheckpointLog.hxx"
#include "netplay/SfxtInput.hxx"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sfxt::replay {

constexpr char kMagic[8] = {'S', 'F', 'X', 'T', 'R', 'E', 'P', 'L'};
// Format 3 (SFxT Ember Beta 18): a frame keeps the decisions it played, not the prompt words: the intro's skip and the
// WIN's rematch answer. A frame the battle ignores is never rolled back, so its word can be GGPO's guess of the other
// machine's input, while the decisions are the same on both. A format-2 file (prompt words, from before this) is not
// read. The original format 1 has no such decisions and remains readable.
enum class Format : std::uint32_t { Pads = 1, Decisions = 3 };
constexpr auto kFormat = static_cast<std::uint32_t>(Format::Decisions);
constexpr const wchar_t* kExtension = L".sfxtreplay";

// Limits on what a file may hold: two million frames are over nine hours at 60 a second; a record is at most a batch
// of frames or a header, both far below a megabyte.
constexpr std::size_t kMostFrames = 2'000'000;
constexpr std::size_t kMostRecordBytes = 1u << 20;

enum class RecordKind : std::uint8_t { Header = 1, Session = 2, Frames = 3, Checkpoints = 4, Result = 5, End = 6 };

// A side's team as Ember's roster numbers it (SfxtRoster: the list's portraits); -1 none.
struct TeamPicks {
	int point = -1, partner = -1;
	bool operator==(const TeamPicks&) const = default;
};

// The copy of Ember and of the game a replay was recorded on; a playback needs its exe, data and battle alike
// (Unplayable).
struct Copy {
	std::string build;  // the room's build id (ReadBuildId), for the record: a playback does not need it alike
	std::string exe;    // the game's exe build (game::Name of RunningExe)
	std::string data;   // the game data's fingerprint: its patch and version, voices, sim, guests (GameData.hxx)
	std::string battle; // the rollback state's layout (BattleGame::BuildId)
	bool operator==(const Copy&) const = default;
};

struct Header {
	std::string product;         // "SFxT Ember"
	std::string version;         // Ember's version
	Copy copy;
	std::uint64_t startedAt = 0; // UTC seconds, as the launch was armed
	std::array<TeamPicks, 2> teams{};
	std::int64_t stageChoice = -1; // the room's stage choice (the roster's)
	int gameRule = 0;              // the table's gem rule
	game::BattleLaunch launch;     // the Versus launch both copies made, the room's seed in it
};

struct Session {
	int side = 0;       // this copy's side: 0 P1, 1 P2
	int inputDelay = 0; // the delay this copy played at, for the record
	std::array<std::string, 2> names; // as the room named each side (UTF-8); empty when it named none
	bool operator==(const Session&) const = default;
};

struct Result {
	int stateFrame = -1;     // the state frame the result was read from
	int confirmedInput = -1; // the confirmed input it was final at
	int winnerSide = -1;     // 0 or 1; -1 a draw
	std::array<int, 2> roundsWon{};
	bool operator==(const Result&) const = default;
};

enum class EndKind : std::uint8_t {
	Finished = 1, // the result was taken and the battle ended
	Failed = 2,   // the session failed before the result (the other machine left, the state was lost)
	Left = 3,     // the match was left before its result
	Cut = 4,      // the recording stopped before the match did (frames lost, a file that could not be written)
};
const char* Name(EndKind kind);

struct End {
	EndKind kind = EndKind::Finished;
	std::string why; // a failure's or a cut's reason (UTF-8, short); empty otherwise
	bool operator==(const End&) const = default;
};

struct Replay {
	Header header;
	std::optional<Session> session;
	std::vector<netplay::FrameRecord> frames; // from frame 0: each frame as it was played (the pads the game got and the decisions)
	std::vector<netplay::Checkpoint> checkpoints;
	// The games the file holds, in order: one result each. A battle that went on in place (a Rematch both chose) has
	// several, its restarts played from the frames' decisions as the session plays them.
	std::vector<Result> games;
	std::optional<End> end;
	// Why the reading stopped before the file's end: a record cut short (the game stopped while writing it), damaged,
	// or out of order. Empty when every byte was read.
	std::string stopped;
	Format format = Format::Decisions;
};

// The match did not end as a match: no End record (the game or the PC stopped while it was recorded), or one that is
// not Finished. Such a replay is listed "ended early" and plays to where its frames stop.
bool EndedEarly(const Replay& replay);
// Why the copy `here` cannot play `replay` (the reason as a player reads it), or nothing: it has frames, and was
// recorded on this game data, exe and battle layout. The build of Ember it was recorded by may be another (an earlier
// Beta): the header's launch names the game's own fighters and stage, and whatever a later build plays differently
// shows as checkpoints that differ, which ReplayPlayback tells the player.
std::optional<std::string> Unplayable(const Replay& replay, const Copy& here);

// The file's first bytes: the magic, the format and the header record.
std::string EncodeStart(const Header& header);
// One record each.
std::string EncodeSession(const Session& session);
// `frames` from frame `first` (each frame as it was played: the pads the game got and the decisions).
std::string EncodeFrames(int first, std::span<const netplay::FrameRecord> frames);
std::string EncodeCheckpoints(std::span<const netplay::Checkpoint> checkpoints);
// One game's result: a file may hold several, in the order the games were played.
std::string EncodeResult(const Result& result);
std::string EncodeEnd(const End& end);

// A replay file's bytes. False, the reason in *error, when they are not a replay this build reads. True otherwise,
// with everything up to the first record that does not read.
bool Decode(std::string_view bytes, Replay* out, std::string* error);

// The header record's payload (ReplayHeader.cxx): the header as JSON, and back. False when the JSON does not read or a
// field is missing or of another type.
std::string HeaderJson(const Header& header);
bool HeaderFromJson(std::string_view json, Header* out);

} // namespace sfxt::replay
