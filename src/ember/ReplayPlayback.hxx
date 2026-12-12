#pragma once

// A replay played again (docs/design/EMBER_REPLAYS.md, "Playback"): the file is read and checked against this copy (its
// game data, exe and battle layout, whatever build of Ember recorded it: replay::Unplayable), its Versus launch is made again from the main menu (the
// fighters, costumes, gems, stage and rules, with the room's seed), and its battle plays the recorded frames under the
// rollback core with no peer (NetplayBattle on a netplay::ReplaySeat). The battle leaves once the file's last frame is
// played; a file that ended early stops where its frames stop; the player's Stop watching leaves it before then (Stop).
// A restart for a seek keeps the playback and its controls alive across the return to the main menu.
//
// The checkpoints the battle confirms are compared with the file's own as they come: a replay that plays apart from its
// recording is logged once, with the first frame that differs. "replay:" lines in sfxt.log name the file.
//
// RoomBattle owns it, beside the room's matches on the one NetplayBattle: a replay starts only when no match is armed
// or playing, and none starts while it plays. Game thread.

#include "battle/NetplayBattle.hxx"
#include "battle/ReplayFile.hxx"
#include "ember/ReplayControls.hxx"
#include "common/ReplayInputLane.hxx"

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
	std::optional<std::string> Play(const std::filesystem::path& path, sfxt::netplay::LateSide late = {}, bool meter = false);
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
	};
	std::optional<Played> TakePlayed();

private:
	// The replay being played.
	struct Current {
		std::string name;                          // the file's name, for the log
		sfxt::replay::Replay replay;               // the recording's frames move into seat
		sfxt::netplay::Seat seat;
		std::shared_ptr<const sf4e::replaylane::Lanes> lanes;
		bool restarting = false;
		std::size_t compared = 0;                  // the battle's checkpoints compared so far
		std::optional<int> apartFrom;              // the first checkpoint that differed (logged once)
		bool started = false;
		std::size_t games = 0;                     // the game results taken so far (a battle that went on in place has several)
		bool stopped = false;                      // the player stopped it (Stop), for the log
		std::optional<sfxt::battle::Ending> ended; // the battle ended; over once the main menu is back
	};
	std::optional<std::string> Launch(const sfxt::game::BattleLaunch& launch);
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
