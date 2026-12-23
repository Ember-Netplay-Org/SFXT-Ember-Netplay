#pragma once

// The library's Battle for SFxT (sf4e/sf4e__GameAdapter.hxx; docs/design/EMBER_ROLLBACK_CORE.md section 5.4, SFV
// Ember's RoomBattle in SFxT's shape): a room's match played as a netplay battle under the rollback core. It owns the
// process's battle stack (battle/BattleStack) and its one NetplayBattle, and tells the runtime what the battle does.
//
// One match, in order (docs/design/EMBER_MATCH_FLOW.md for the launch):
//   Enter            the room's match as a game::BattleLaunch (RoomLaunch), armed for the next Versus, the main menu asked
//                    for Versus, NetplayBattle armed with the room's seed
//   Poll (each tick) NetplayBattle bound its battle: NotifyRuntimeBattleLoaded
//   OnSessionSynced  every member's battle has loaded: this copy's side, ports and granted delay from the runtime
//                    (GetRuntimeMatchEndpoints, BindRuntimeInput, ReleaseRuntimePortToGgpo), the session started
//                    (NoteRuntimeMatchStart), or the match left with the runtime's notice
//   Poll             the GGPO phase (NotifyGgpoSyncPhase), the link's notices, the result once it is taken on a confirmed
//                    frame (NotifyRuntimeMatchResult); after the battle is gone and the main menu is back, the match's end
//                    (NotifyMatchEnded, or NotifyRuntimeBattleClosedWithoutSession when no session ran)
// Retire, Abort and Fail leave the battle (NetplayBattle::Leave).
//
// Rematch in place (docs/design/EMBER_MATCH_FLOW.md "Rematch in place"): a game's result the room offers a next one for
// is held over its WIN, and the post-match prompt decides. Each fighter's Rematch rides in the frame's prompt word
// (NetplayBattle::SetPromptSource, the library's LocalRematchPromptBits); the frame's decision is the same on both
// machines, and when both chose, the battle's own Restart message starts the next game in the same battle (GameBattle).
// The room hears the held result only then, as a game of the running match (NotifyRuntimeMatchResult continued), or at
// the match's end; each game is its own replay file. A watcher's battle restarts the same way, and counts the games its
// stream shows end (NotifyRuntimeWatchedGame). A Rematch whose pick or payload changed (an Ultra changed on the prompt)
// leaves the battle as a Random pick's does: the library sends no prompt bits for it, the WIN runs out, and the next
// game is the room's Ready.
//
// Watchers (docs/design/EMBER_SPECTATE.md, "Drain after the result"; ember/RoomWatch): a member in a later slot than the fighters' watches the
// match: its battle enters and loads as a fighter's does, its session plays P1's stream, and it reports no result. P1
// streams to every watcher whose link is up, ends the links of those it drops, and keeps its session after the result
// while the runtime drains them (SpectatorStreams, SetDrainingSpectators).
//
// Every match a fighter plays is recorded as it is played (ReplayRecording: the header at Enter, the session, the frames
// each Poll, the result, the end at Close), into the data folder's replays folder (docs/design/EMBER_REPLAYS.md). A
// replay is played again on the same battle between matches (ReplayPlayback, polled first each tick): no room match
// enters while it plays, and its session is not the room's (Live and the link's readings see none).
//
// Installed once (InstallRoomBattles) after the sidecar's own hooks; until then, and when the install failed, every
// room match is refused with UnsupportedMatch. Game thread.

#include "battle/BattleStack.hxx"
#include "battle/NetplayBattle.hxx"
#include "ember/ReplayPlayback.hxx"
#include "ember/ReplayRecording.hxx"
#include "ember/RoomBattleInstall.hxx"
#include "game/MenuFlow.hxx"
#include "game/VersusLaunch.hxx"

#include "common/MatchResult.hxx"
#include "common/MatchTelemetry.hxx"
#include "sf4e/sf4e__GameAdapter.hxx"
#include "sf4e/sf4e__RuntimeEvents.hxx"

#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace sfxte {

class RoomBattle final : public ember::game::Battle {
public:
	// The battle stack hooked, NetplayBattle the battle driver and the frame end's client,
	// the lab's lendings in. False (logged) when the stack could not be installed. `matchStarted`: BattleStack::Install's.
	// Replays go to `dataDir`\replays (none with an empty one).
	bool Install(sfxt::game::BattlePatches::MatchStarted matchStarted, const NetplayDevelopment& development,
	             const std::filesystem::path& dataDir);
	// Every outer tick (EmberHost's GameTick::PollBattle).
	void Poll();
	// The netplay battle, for the desync check; null before Install, and while a replay plays (its checkpoints are no
	// room match's).
	const sfxt::battle::NetplayBattle* Netplay() const { return netplay_ && !playback_.Playing() ? &*netplay_ : nullptr; }
	// The same, to drive: a lab build's developer mesh (DevMesh).
	sfxt::battle::NetplayBattle* Netplay() { return netplay_ && !playback_.Playing() ? &*netplay_ : nullptr; }
	// Until the first simulated update the native models are still in their bind poses.
	bool WaitingForFirstFrame() const {
		if (!entered_ || !netplay_) return false;
		const auto phase = netplay_->Phase();
		return phase == sfxt::battle::BattlePhase::Loaded || phase == sfxt::battle::BattlePhase::Synchronizing;
	}
	// The match this copy entered last, as the game launched it (both teams, the stage), for a desync's report; none
	// before the first.
	const std::optional<sfxt::game::BattleLaunch>& Launched() const { return launched_; }
	// A lab build's forced desync (NetplayDevelopment::desyncFrom): the GGPO frame from which the desync check changes
	// this copy's checkpoint hashes; -1 none.
	int ForcedDesyncFrom() const { return forcedDesyncFrom_; }
	// The battle's phase as the last Poll saw it, for another thread (the hang watchdog's line).
	sfxt::battle::BattlePhase PublishedPhase() const { return publishedPhase_; }
	// No room match is entered, armed or playing (anything that holds the game between matches may run).
	bool Idle() const {
		return !entered_ && !playback_.Playing() && (!netplay_ || netplay_->Phase() == sfxt::battle::BattlePhase::Idle);
	}
	// Replays played again on the room's battle, between the room's matches (the Replays screen's).
	ReplayPlayback& Playback() { return playback_; }
	// Where the room's matches are recorded (<data folder>\replays), set as Install starts; empty before.
	const std::filesystem::path& ReplaysFolder() const { return replay_.Folder(); }

	// ember::game::Battle
	Entry Enter() override;
	void OnSessionSynced() override;
	void DropNextBattle() override;
	bool Live() const override;
	void Retire(const char* label) override;
	void Abort(const char* reason, sf4e::NoticeSeverity severity, bool left) override;
	void Fail() override;
	bool ResultHeld() const override { return heldResult_.has_value(); }
	// From the game's WIN (or DRAW) screen until the next game starts in place or the battle closes. SFxT's battle reports
	// its end (System vf9) only after the WIN and the outro, on the frame it leaves, so the prompt opens with the WIN
	// screen instead: its asking time runs while the WIN and the outro play, and a Rematch both chose posts the Restart
	// on its decision frame (GameBattle), as SF4's goes on from its WIN.
	bool ResultScreenShown() const override { return netplay_ && netplay_->ResultScreenUp(); }
	sf4e::room::MatchResult GameResult() const override { return gameResult_; }
	unsigned RematchChoices() const override;
	unsigned RematchDeclines() const override { return 0; } // SFxT's input carries no decline bit
	unsigned GamesPlayedInPlace() const override { return gamesInPlace_; }
	// Over the WIN of a game that may go on in place (game/MenuFlow's UPDATE task): a live session's prompt has not
	// ended, over the result this room took or over a replay's own WIN. Game thread, as the UPDATE task and Poll are.
	bool Holding() const;
	ember::game::LinkSample Sample() const override;
	int DisconnectCountdownMs() const override;
	unsigned RecentRollbackFrames() const override;
	sf4e::GamePing::Summary PingSummary() const override { return telemetry_.pings.Summarize(); }
	sf4e::RollbackHud::Totals RollbackTotals() const override;
	void PollTelemetry() override;
	void ResetPacing() override {}
	std::size_t SpectatorStreams() const override;
	bool DrainingSpectators() const override { return draining_; }
	void SetDrainingSpectators(bool draining) override;
	bool SpectatorBacklog(int& frames) const override;
	int VerificationHeldAt() const override { return -1; }
	void ClearVerification() override {}

private:
	// The session's link as the player hears it: an unstable connection as it starts, its return, a fighter gone.
	void NoteLink();
	void NoteSyncPhase(sf4e::GgpoSyncPhase phase);
	// Back at the main menu after the match's end: the runtime hears it.
	void Close(const sfxt::battle::Ending& ending);
	// A game's result was taken: held over its WIN when the room offers the next game in place, else the match's end.
	void NoteResult(const sfxt::battle::BattleResult& result);
	// The battle's own Restart went through and the next game started, once GGPO confirmed it: the held result is a game
	// of this match.
	void ContinueInPlace();
	// A game's result, to the room (a fighter's) or the watcher's count of the games its stream shows.
	void ReportResult(const sfxt::battle::BattleResult& result, bool continued);
	const sfxt::netplay::RollbackSession* LiveSession() const;
	// This copy's seat when it watches the match, else null.
	const sfxt::netplay::WatcherSeat* Watched() const { return seat_ ? std::get_if<sfxt::netplay::WatcherSeat>(&*seat_) : nullptr; }

	std::unique_ptr<sfxt::battle::BattleStack> stack_;
	std::optional<sfxt::battle::NetplayBattle> netplay_;
	void (*routeSession_)(sfxt::netplay::GgpoLink& link) = nullptr;   // a lab build's (NetplayDevelopment::routeSession)
	int forcedDesyncFrom_ = -1;                    // a lab build's (NetplayDevelopment::desyncFrom)
	std::optional<sfxt::game::BattleLaunch> launched_;

	bool entered_ = false;                         // a match was entered and has not been closed
	std::atomic<sfxt::battle::BattlePhase> publishedPhase_{sfxt::battle::BattlePhase::Idle}; // Poll's, for other threads
	bool loadedTold_ = false;                      // the runtime heard the battle has loaded
	bool linkWarned_ = false, peerLossTold_ = false;
	std::optional<sfxt::battle::Ending> ended_;    // the match ended; closed once the main menu is back
	sf4e::GgpoSyncPhase phase_ = sf4e::GgpoSyncPhase::None;
	sf4e::NetplayFacade::RuntimeMatchEndpoints endpoints_;
	std::optional<sfxt::netplay::Seat> seat_;        // this copy's seat in the match, once its session starts
	bool streamLossTold_ = false;                    // a watcher's stream loss was told
	bool draining_ = false;                          // the runtime drains P1's watchers (SetDrainingSpectators)
	sf4e::room::MatchResult gameResult_ = sf4e::room::MatchResult::Abort;
	std::optional<sfxt::battle::BattleResult> heldResult_; // taken, held over the WIN for the prompt
	unsigned gamesInPlace_ = 0;                            // the games of this battle the room heard
	bool rematchAvailable_ = false;                        // the game's Restart address row is in this exe
	sf4e::MatchTelemetry telemetry_;
	// Each other fighter's round trip at the last telemetry poll, by GGPO player (Rift::pingByPlayer), for the HUD's
	// own link per fighter (LinkSample::seats).
	decltype(sfxt::netplay::RollbackSession::Rift::pingByPlayer) seatPings_ = sfxt::netplay::RollbackSession::Rift{}.pingByPlayer;
	ReplayRecording replay_;
	ReplayPlayback playback_;
};

// The process's one RoomBattle (the game adapter's Battle).
RoomBattle& RoomBattles();

} // namespace sfxte
