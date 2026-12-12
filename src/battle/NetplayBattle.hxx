#pragma once

// One armed match under the rollback core (docs/design/EMBER_ROLLBACK_CORE.md sections 4.4, 4.7 and 5.3; package A3):
// the battle the room's launch starts, bound to GameBattle and played through one RollbackSession, paced by FramePacer
// through the game's frame limiter. The room's side (ember/RoomBattle) arms it, hands it the session's plan once every
// member's battle has loaded, and reads what it reports (its phase, its result, how it ended); nothing here knows the
// library. Game thread only.
//
// The phases, in order (Name):
//   Idle           nothing armed: every battle runs the game's own update
//   Armed          the next launched battle (MatchFlow::takeLaunchedBattle) is this match's
//   Loaded         its battle is bound (GameBattle::Bind with the room's seed) and held at its first frame: the game's
//                  update does not run until the session starts (StartSession) and GGPO runs
//   Synchronizing  the session started; the battle is held until GGPO runs, then steps
//   Running        each update is one RollbackSession::Step on this machine's pad; the pacer samples after it; at the
//                  frame's end (BeforeLimiter) the session is polled. After every GGPO call: confirmed checkpoints are
//                  logged ("checkpoint: <frame> <hash>") and kept, and the game's events (GameBattle::TakeConfirmedEvent)
//                  are taken once their frames are confirmed
//   Finished       the last event taken is a game's result; the outro (frames whose inputs the game ignores) steps on until the battle
//                  leaves by itself. If the other machine goes now (its battle left first: GGPO holds this one for
//                  half a second, or drops the peer), the session closes and the battle runs the game's own update
//                  alone: the frames left read no input, so both machines play them alike. The battle's own Restart
//                  (the next game in place) taken after it is Running again, so the next game's result is taken too
//   Alone          no session: the battle runs the game's own update until it is gone; when it is to leave early (Leave,
//                  a failure before the result) the match flow is asked to leave every update
// The System's destructor (BattleGone) ends the match: Idle again, with its Ending to take.
// A replay's battle (netplay::ReplaySeat, ember/ReplayPlayback) goes through the same phases on the file's frames, with no
// peer: its session runs at once, its result is taken on the frame it is played, and once the last frame is played the
// battle leaves (LeaveReason::ReplayEnded).
// A watcher's battle (netplay::WatcherSeat) goes through the same phases on P1's stream: its steps play the frames P1
// streamed, its result is taken on the frame it is played, and a stall after it is P1's stream gone quiet. P1's session
// stays after its result while it still streams to watchers (EndSession), until the room's drain releases it.
//
// Every frame's time by part (FrameTimes): GameBattle's steps, the session's Step and poll, the frame's whole work; a
// frame over the budget gets a "hitch:" line naming its parts.
//
// This machine's pad is the director's slot 0 as the game reads it: the launch gives slot 0 the first device on every
// machine (VersusLaunch ShapeOf), and GGPO then hands it to the slot this machine plays (GameBattle::PadsFor, through the
// seat's DirectorSlots: GGPO players in the room's seat order, the leads then each side's partner).
//
// This machine's prompt word rides beside that pad (LocalPrompt, the one place it is made): the intro's skip ask (a Start
// press the menu pads' update saw, from then until the fight begins; netplay/IntroSkipPrompt.hxx) and the fighter's
// rematch bits (SetPromptSource; netplay/RematchPrompt.hxx). The session carries the word as it is given; both asks
// follow netplay/ConfirmedPrompts.hxx there.

#include <array>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "battle/FrameTimes.hxx"
#include "battle/GameBattle.hxx"
#include "battle/InPlaceGames.hxx"
#include "battle/SaveWatch.hxx"
#include "game/BattleDriver.hxx"
#include "game/FrameLimiter.hxx"
#include "game/MenuFlow.hxx"
#include "game/SidePlayers.hxx"
#include "netplay/FramePacer.hxx"
#include "netplay/NetplayLog.hxx"
#include "netplay/RollbackSession.hxx"

namespace sfxt::battle {

enum class BattlePhase { Idle, Armed, Loaded, Synchronizing, Running, Finished, Alone };
const char* Name(BattlePhase phase);

// How an armed match ended.
struct Ending {
	enum class Kind {
		Finished,  // the last game event taken was a result
		Failed,    // its session failed before the result (Session().GetFailure() says why)
		Left,      // it was left before its result (Leave, or the battle went by itself)
		NotPlayed, // disarmed or left before its battle came
	} kind = Kind::NotPlayed;
	bool sessionStarted = false;
};
const char* Name(Ending::Kind kind);

// The match flow a battle is claimed from and left through (game/VersusLaunch TakeLaunchedBattle, game/MenuFlow
// RequestLeaveBattle): the game's own in the product, a test's in the tests.
struct MatchFlow {
	bool (*takeLaunchedBattle)() = nullptr;
	game::LeaveAnswer (*requestLeave)(game::LeaveReason reason) = nullptr;
};

// A pad word's directions (up 1, down 2, left 4, right 8, as lab/LabBot.hxx names them); its buttons are above them.
constexpr std::uint16_t kPadDirections = 0x000F;

// Where this machine's pad comes from instead of its controller: a developer's bot (lab builds). Asked at every step with
// the director slot this machine plays and the session frame the pad is for: a step that does not advance
// (synchronizing, a prediction stall) asks again for the same frame and must get the same pad, so the copies' bots stay
// frame for frame together whatever each copy's stalls (a mirrored pair stays a mirror). The battle that owns it says
// when a battle's session begins and how many input slots it has (BeginBattle, before the first PadFor); within one the
// frames asked never go back.
class PadSource {
public:
	virtual ~PadSource() = default;
	virtual void BeginBattle(game::SidePlayers sides) = 0;
	virtual std::uint16_t PadFor(int slot, int frame) = 0;
};

class NetplayBattle final : public game::BattleDriver, public game::FrameEndClient {
public:
	// The director slot this machine's pad is read from (see above).
	static constexpr int kLocalPadSlot = 0;

	NetplayBattle(GameBattle& game, MatchFlow flow, netplay::LogSink log);
	~NetplayBattle() override;
	NetplayBattle(const NetplayBattle&) = delete;
	NetplayBattle& operator=(const NetplayBattle&) = delete;

	// The next launched battle is this match's, played on the room's seed. Only from Idle.
	bool Arm(std::uint32_t seed);
	// The match is dropped before its battle came (its Ending: NotPlayed).
	void Disarm();
	// Every member's battle has loaded: the session starts on this machine's seat in the match (netplay/SessionSeat: a
	// fighter or a watcher, as the room grants it). False (the reason in *why) when no battle waits for it, or the seat
	// or GGPO refused; the caller then leaves the match.
	bool StartSession(const netplay::Seat& seat, std::string* why);
	enum class Restore { Missing, Loaded, Failed };
	Restore RestoreReplay(int target);
	// The room or the player ends the match: the session closes and the battle leaves for the main menu (an outro after
	// the result is cut short). Before the battle came, the match is dropped.
	void Leave(game::LeaveReason reason);
	// The room no longer has this match (it failed, or the room closed) while its battle is loaded and has no session yet
	// (Loaded): the battle leaves (Aborted), as no live session is there for the room's teardown (the library's
	// CancelLocalMatch, which aborts a live one) to end. In every other phase nothing happens: an armed match is the
	// room's to drop, a synchronizing or running session is live, so the teardown aborts it.
	void MatchGone();
	// The session P1 drains for its watchers after the match's result (EndSession) closes: the room's drain of them is over.
	void ReleaseWatchers();
	// P1's: the match slots of the watchers its session dropped or lost since the last call (the room ends their links).
	std::vector<std::size_t> TakeDroppedWatchers() { return session_.TakeDroppedWatchers(); }

	// Null: this machine's controller (the director's slot 0 as the game reads it).
	void SetPadSource(PadSource* source) { padSource_ = source; }
	// This fighter's Rematch prompt bits for one frame (the library's LocalRematchPromptBits; null: none), for the prompt
	// word (LocalPrompt), which the game never reads.
	using PromptSource = unsigned (*)();
	void SetPromptSource(PromptSource source) { promptSource_ = source; }
	// The frame's prompt decision, as game/GameBattle keeps it.
	const netplay::RematchPrompt& Prompt() const { return game_.Prompt(); }
	// The battle's game events, once each and in order, on the update they were taken (GameBattle::TakeConfirmedEvent:
	// a game's result once its frame is confirmed, then the Restart that starts the next game in place, and so on).
	std::optional<GameEvent> TakeEvent();
	// The game's WIN (or DRAW) screen is up over this game's result (GameBattle::ResultScreenUp).
	bool ResultScreenUp() const { return game_.ResultScreenUp(); }
	// The game's Restart address row is present: the WIN may be held for the prompt.
	bool RestartAvailable() const { return game_.RestartAvailable(); }
	// Whether the WIN is held for the prompt now (game/MenuFlow's UPDATE task, through ember/RoomBattle): a live session
	// whose frames hold it. The frames alone decide, a room match's and a replay's alike, so both machines hold the same
	// frames (netplay/RematchPrompt.hxx).
	bool HoldsWin() const { return session_.Live() && game_.Prompt().Holding(); }
	// The bits of this machine's pad word that are held back from the fight this frame (fight chat's quick-line chord
	// holds the directions, kPadDirections); null: none.
	using LocalHold = std::uint16_t (*)();
	void SetLocalHold(LocalHold hold) { localHold_ = hold; }
	// The pacer's knobs (netplay::PaceTuning's defaults until tuned).
	void TunePacing(const netplay::PaceTuning& tuning) { pacer_.Tune(tuning); }
	// A developer's view of the session's saves (lab builds; null: none).
	void SetSaveWatch(SaveWatch* watch) { game_.SetSaveWatch(watch); } // before any session starts

	BattlePhase Phase() const { return phase_; }
	const netplay::RollbackSession& Session() const { return session_; }
	const netplay::FramePacer& Pacer() const { return pacer_; }
	// How the match ended, once, after its battle is gone (or it was dropped).
	std::optional<Ending> TakeEnding();
	// This battle's confirmed checkpoints so far, in frame order (the desync check's and the log's).
	std::span<const netplay::Checkpoint> Checkpoints() const { return checkpoints_; }
	// The part sums of one of the latest kRecentParts confirmed checkpoints (netplay/CheckpointParts.hxx), null once it is
	// older or not one; and each part's name (GameBattle::CheckpointPartName). The desync check sends them with the
	// checkpoint and compares them when the hashes differ: the room client buffers no more of a sender's hashes than this.
	static constexpr std::size_t kRecentParts = 64;
	const netplay::PartSums* RecentParts(int frame) const;
	std::string CheckpointPartName(std::size_t part) const { return game_.CheckpointPartName(part); }
	// The latest checkpoints' saves, bytes and all (GameBattle::CheckpointImagesKept): what a desync report carries of the
	// parts that differ.
	const CheckpointImages& CheckpointImagesKept() const { return game_.CheckpointImagesKept(); }
	// This machine's seat as logs name it (netplay::Label: "P2", "P1's partner", "a watcher") and the round of the match
	// now, for a desync's report.
	const std::string& LocalSeat() const { return localSeat_; }
	std::optional<int> Round() const { return game_.Round(); }

	// game::BattleDriver
	int Update(game::BattleUpdate& update) override;
	void BattleGone(void* system) override;
	// game::FrameEndClient
	void BeforeLimiter() override;
	double LimiterPeriodMs(double periodMs, double elapsedMs) override;
	void LimiterDone(double periodMs, double frameMs) override;

private:
	void Begin(void* system);
	int Step();
	// This machine's prompt word for the frame Step plays: the intro's skip ask while this fighter's battle has not
	// reached its fight, and the rematch bits.
	std::uint32_t LocalPrompt();
	// After each GGPO call: checkpoints, the game's events, a failure, the other machine gone after the result.
	void AfterGgpoCalls();
	// A game event taken: kept for the room, and the phase it leaves the battle in (Finished after a result, Running
	// after the Restart).
	void Follow(const GameEvent& event);
	// The battle goes on without a session (Alone); with `leave`, it is asked to leave every update.
	void GoAlone(std::optional<game::LeaveReason> leave, const char* why);
	void End(Ending::Kind kind);
	void CloseSession();
	// The battle is done with its session: it closes, or, after this match's result while P1 still streams to watchers,
	// drains for them until ReleaseWatchers (RollbackSession::DrainWatchers).
	void EndSession();
	// The lab's save watch ends this session's battle (both ends of a session).
	void EndSaveWatch();
	void LogPacing(const char* when) const;

	GameBattle& game_;
	MatchFlow flow_;
	netplay::LogSink log_;
	FrameTimes times_;
	netplay::RollbackSession session_;
	netplay::FramePacer pacer_;
	PadSource* padSource_ = nullptr;
	PromptSource promptSource_ = nullptr;
	LocalHold localHold_ = nullptr;

	BattlePhase phase_ = BattlePhase::Idle;
	std::uint32_t seed_ = 0;
	void* system_ = nullptr;                 // the bound battle's System, from Loaded until it is gone
	std::optional<game::LeaveReason> leave_; // Alone and leaving early
	std::optional<Ending::Kind> endKind_;    // decided as it happened (result, failure, leave)
	bool sessionStarted_ = false;
	std::string localSeat_;
	int localSlot_ = 0;         // the director slot this machine's pad drives
	bool localFighter_ = false; // this machine has a fighter in the match (a watcher or a replay has none)
	bool fought_ = false;                    // a frame that reads the players' inputs has been played (X4's line)
	bool introSkipAsked_ = false;            // this fighter pressed Start since the match was armed
	int stalledAfterResult_ = 0;             // updates in a row GGPO held after the result
	std::deque<GameEvent> events_;           // taken from the game, not yet handed over
	std::optional<Ending> ending_;           // not yet handed over
	std::vector<netplay::Checkpoint> checkpoints_;
	std::array<netplay::HashedCheckpoint, kRecentParts> recentParts_{}; // checkpoint n at n % kRecentParts; frame -1: none
	int nextPaceLine_ = 0;
	unsigned sessions_ = 0;                  // sessions started by this process (the save watch's battle number)
	bool saveWatchOpen_ = false;             // the save watch has begun this session's battle
};

} // namespace sfxt::battle
