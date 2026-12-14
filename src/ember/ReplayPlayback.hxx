#pragma once

// Watch uses the archived cast and seed to enter a local battle with SFxT's
// native replay director. The session keeps the archive clock, recorded menu
// decisions and snapshots; loading a snapshot never re-enters the main menu.
//
// Watch compares live round results and winners with the recording. The
// rollback diagnostic compares memory checkpoints on a matching layout.
//
// RoomBattle owns it, beside the room's matches on the one NetplayBattle: a replay starts only when no match is armed
// or playing, and none starts while it plays. Game thread.

#include "battle/NetplayBattle.hxx"
#include "battle/ReplayFile.hxx"
#include "ember/ReplayControls.hxx"
#include "game/VersusLaunch.hxx"
#include "common/ReplayInputLane.hxx"
#include "common/ReplayRequest.hxx"

#include <memory>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace sfxte {

class ReplayPlayback {
public:
	// `battle` plays the replays; `battleId` is its rollback state's layout (BattleGame::BuildId), part of this copy.
	void Install(sfxt::battle::NetplayBattle& battle, std::string battleId);

	// Plays the replay at `path` from the main menu: nothing when it starts, else why it cannot (as a player reads it;
	// logged too). `late`: on time for a player; late for a lab build's rollbacks on the recorded match
	// (netplay::ReplaySeat::late).
	enum class Purpose { Watch, Render };
	std::optional<std::string> Play(const std::filesystem::path& path, sfxt::netplay::LateSide late = {}, bool meter = false,
	                                Purpose purpose = Purpose::Watch);
	struct Progress {
		std::size_t game = 1, games = 0;
		bool running = false, ended = false, failed = false;
	};
	Progress Position() const;
	ReplayControls& Controls() { return controls_; }
	std::shared_ptr<const sf4e::replaylane::Lanes> Lanes() const { return playing_ ? playing_->lanes : nullptr; }
	const sfxt::netplay::RollbackSession& Session() const { return battle_->Session(); }
	// Each outer tick: the session once the battle has loaded, the checkpoints compared, the end.
	void Poll();
	void PollControls();
	// Stop watching from the replay menu: the battle leaves as at the file's last frame
	// (LeaveReason::ReplayStopped), and the playback is over once the main menu is back, as after any replay. Only while
	// Stoppable; nothing otherwise.
	void Stop();
	// Stop acts now: the replay's session plays and its battle has not left. Not while its Versus is still being
	// entered (the launch would be left half made), nor once the battle leaves on its own.
	bool Stoppable() const;
	// Recorded identities are available from launch, independent of whether the battle can step yet.
	const sfxt::replay::Session* RecordedSession() const {
		return playing_ && playing_->replay.session ? &*playing_->replay.session : nullptr;
	}
	// A replay is being played, from Play until the main menu is back after its battle.
	bool Playing() const { return playing_.has_value(); }
	// Installed: replays can be played.
	bool Ready() const { return battle_ != nullptr; }

	// How the last replay played, once it is over: the frame it ended on, and the first checkpoint that differed from
	// its recording, if one did. Taken once.
	struct Played {
		int frames = 0;
		std::optional<int> apartFrom;
		sf4e::replay::WatchOutcome outcome;
	};
	std::optional<Played> TakePlayed();

private:
	// The replay being played.
	struct Current {
		std::string name;                          // the file's name, for the log
		sfxt::replay::Replay replay;               // the recording's frames move into seat
		sfxt::netplay::Seat seat;
		std::shared_ptr<const sf4e::replaylane::Lanes> lanes;
		enum class Exit { Natural, Stop, Stalled } exit = Exit::Natural;
		std::size_t scanned = 0, compared = 0;     // checkpoints consumed; those with a recorded counterpart
		std::optional<int> apartFrom;              // the first checkpoint that differed (logged once)
		bool started = false;
		std::size_t games = 0;                     // the game results taken so far (a battle that went on in place has several)
		std::size_t game = 1;                      // Restart, not a KO or a round reset, starts a new video.
		std::optional<sfxt::battle::Ending> ended; // the battle ended; over once the main menu is back
	};
	std::optional<std::string> Launch(const sfxt::game::BattleLaunch& launch, sfxt::game::BattleUse use);
	void Compare(Current& current) const;
	Played Finish(const Current& current, const sfxt::battle::Ending& ending);

	sfxt::battle::NetplayBattle* battle_ = nullptr;
	std::string battleId_;
	ReplayControls controls_;
	std::uint32_t sessions_ = 0;
	std::optional<Current> playing_;
	std::optional<Played> played_;
};

} // namespace sfxte
