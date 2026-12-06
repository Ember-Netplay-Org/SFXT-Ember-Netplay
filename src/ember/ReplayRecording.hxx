#pragma once

// A room match's replay file (docs/design/EMBER_REPLAYS.md section 4): battle/ReplayRecorder into
// <data folder>\replays\<local time>_<P1 point>-<P2 point>.sfxtreplay, the bytes written in order by a thread of its own
// (JobThread), so a slow disk never holds a battle frame. RoomBattle tells it each step of its match: the launch (the
// header, written at once, so even a game that dies loading the battle leaves the launch that killed it), the session,
// the frames after every tick, the result, the end.
//
// Its "replay:" lines in sfxt.log name the file. A crash or problem report carries that log, so it says which replay to
// ask the player for; while a file is open a crash's own "crash:" lines name it too, last in the log (sfxt/CrashNote),
// so the report's tail of the log holds it however long the match logged. The Replays screen lists the file, marked as
// ended early when it has no clean end, with Show in folder to pick it up.
//
// A match that ends without one frame recorded (dropped before its battle, a session that never ran) leaves no file.
// A watching copy (docs/design/EMBER_SPECTATE.md) records nothing: the fighters' copies hold the match's replay.
// Game thread.

#include "battle/BattleResult.hxx"
#include "battle/NetplayBattle.hxx"
#include "battle/ReplayRecorder.hxx"
#include "ember/JobThread.hxx"
#include "ember/RoomLaunch.hxx"
#include "game/VersusLaunch.hxx"

#include <filesystem>
#include <memory>
#include <string_view>

namespace sfxte {

// This copy of Ember and of the game, as a replay names it: `battleId` is the rollback state's layout
// (BattleGame::BuildId).
sfxt::replay::Copy ThisCopy(std::string_view battleId);

class ReplayRecording {
public:
	// Where replays go, once at the install: `dataDir`\replays. An empty `dataDir`: none are recorded (logged).
	void SetDataDir(const std::filesystem::path& dataDir);
	// The replays folder (ReplayFolder's FolderOf), empty before SetDataDir or without a data folder.
	const std::filesystem::path& Folder() const { return folder_; }

	// The room's match was launched (`launch`, built from `room`): a new file with its header. `battleId` is the rollback
	// state's layout (BattleGame::BuildId). Nothing is recorded when the file cannot be made (logged). `firstFrame` is the
	// session frame it starts at: 0 for the battle's first game, the restart's frame for a game that went on in place.
	void Begin(const RoomMatch& room, const sfxt::game::BattleLaunch& launch, std::string_view battleId, int firstFrame = 0);
	// The match's session started on this copy's `seat` (after the runtime noted the match's sides, whose names it
	// records). A watcher's seat drops the file.
	void Session(const sfxt::netplay::Seat& seat);
	// Each tick: the frames the battle's session made final, and its confirmed checkpoints.
	void Follow(const sfxt::battle::NetplayBattle& battle);
	void Result(const sfxt::battle::BattleResult& result);
	// The match ended: the last frames and the end, and the file closed (or dropped, with no frame in it).
	void Finish(const sfxt::battle::Ending& ending, const sfxt::battle::NetplayBattle& battle);

private:
	struct OpenFile; // the file's handle and its writes' failure, shared with the jobs that write it
	// Hands bytes to the writer: false once a write has failed.
	bool Queue(std::string_view bytes);
	// The file closed after what is queued; `keep` false deletes it.
	void Close(bool keep);

	std::filesystem::path folder_;
	std::filesystem::path path_;
	sfxt::battle::ReplayRecorder recorder_;
	JobThread writer_;
	std::shared_ptr<OpenFile> file_;
};

} // namespace sfxte
