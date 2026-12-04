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
//                  logged ("checkpoint: <frame> <hash>") and kept, and the result is taken once its frame is confirmed
//   Finished       the result is taken; the outro (frames whose inputs the game ignores) steps on until the battle
//                  leaves by itself. If the other machine goes now (its battle left first: GGPO holds this one for
//                  half a second, or drops the peer), the session closes and the battle runs the game's own update
//                  alone: the frames left read no input, so both machines play them alike
//   Alone          no session: the battle runs the game's own update until it is gone; when it is to leave early (Leave,
//                  a failure before the result) the match flow is asked to leave every update
// The System's destructor (BattleGone) ends the match: Idle again, with its Ending to take.
//
// Every frame's time by part (FrameTimes): GameBattle's steps, the session's Step and poll, the frame's whole work; a
// frame over the budget gets a "hitch:" line naming its parts.
//
// This machine's pad is the director's slot 0 as the game reads it: the launch gives slot 0 the first device on every
// machine (VersusLaunch ShapeOf), and GGPO then hands it to the slot this machine plays (GameBattle::PadsFor, through the
// plan's DirectorSlots).

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "battle/BattleResult.hxx"
#include "battle/FrameTimes.hxx"
#include "battle/GameBattle.hxx"
#include "battle/SaveWatch.hxx"
#include "game/BattleDriver.hxx"
#include "game/FrameLimiter.hxx"
#include "game/MenuFlow.hxx"
#include "game/SidePlayers.hxx"
#include "netplay/FramePacer.hxx"
#include "netplay/NetplayLog.hxx"
#include "netplay/RollbackSession.hxx"

namespace sfxt::battle {

// What the room grants once every member's battle has loaded: how many humans play each side (one machine per input
// slot: two machines in a 1v1, four in a 2v2), this machine among them, each other one's endpoint through the room's
// links, and where each machine's pad goes in the battle.
struct SessionPlan {
	game::SidePlayers sidePlayers = game::SidePlayers::One;
	int localPlayer = 0;                       // this machine's GGPO player (0: P1)
	DirectorSlots slots = DirectorSlots::Identity();
	int inputDelay = 2;
	std::uint16_t localPort = 0;
	std::array<netplay::RollbackSession::Endpoint, netplay::kMaxMachines> remotes{}; // by GGPO player; the local one unused
	// The playing machines: one per input slot.
	int Players() const { return game::SlotsOf(sidePlayers); }
	// This machine's director slot: where its pad goes.
	int LocalSlot() const { return slots.slotOf[static_cast<std::size_t>(localPlayer)]; }
};

enum class BattlePhase { Idle, Armed, Loaded, Synchronizing, Running, Finished, Alone };
const char* Name(BattlePhase phase);

// How an armed match ended.
struct Ending {
	enum class Kind {
		Finished,  // its result was taken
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
	// Every member's battle has loaded: the session starts. False (the reason in *why) when no battle waits for it or
	// GGPO refused; the caller then leaves the match.
	bool StartSession(const SessionPlan& plan, std::string* why);
	// The room or the player ends the match: the session closes and the battle leaves for the main menu (an outro after
	// the result is cut short). Before the battle came, the match is dropped.
	void Leave(game::LeaveReason reason);
	// The room no longer has this match (it failed, or the room closed) while its battle is loaded and has no session yet
	// (Loaded): the battle leaves (Aborted), as no live session is there for the room's teardown (the library's
	// CancelLocalMatch, which aborts a live one) to end. In every other phase nothing happens: an armed match is the
	// room's to drop, a synchronizing or running session is live, so the teardown aborts it.
	void MatchGone();

	// Null: this machine's controller (the director's slot 0 as the game reads it).
	void SetPadSource(PadSource* source) { padSource_ = source; }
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
	// The battle's result, once, on the update it was taken.
	std::optional<BattleResult> TakeResult();
	// How the match ended, once, after its battle is gone (or it was dropped).
	std::optional<Ending> TakeEnding();
	// This battle's confirmed checkpoints so far, in frame order (the desync check's and the log's).
	std::span<const netplay::Checkpoint> Checkpoints() const { return checkpoints_; }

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
	// After each GGPO call: checkpoints, the result, a failure, the other machine gone after the result.
	void AfterGgpoCalls();
	// The battle goes on without a session (Alone); with `leave`, it is asked to leave every update.
	void GoAlone(std::optional<game::LeaveReason> leave, const char* why);
	void End(Ending::Kind kind);
	void CloseSession();
	void LogPacing(const char* when) const;

	GameBattle& game_;
	MatchFlow flow_;
	netplay::LogSink log_;
	FrameTimes times_;
	netplay::RollbackSession session_;
	netplay::FramePacer pacer_;
	PadSource* padSource_ = nullptr;
	LocalHold localHold_ = nullptr;

	BattlePhase phase_ = BattlePhase::Idle;
	std::uint32_t seed_ = 0;
	void* system_ = nullptr;                 // the bound battle's System, from Loaded until it is gone
	std::optional<game::LeaveReason> leave_; // Alone and leaving early
	std::optional<Ending::Kind> endKind_;    // decided as it happened (result, failure, leave)
	bool sessionStarted_ = false;
	int localSlot_ = 0;                      // the director slot this machine's pad drives
	bool fought_ = false;                    // a frame that reads the players' inputs has been played (X4's line)
	int stalledAfterResult_ = 0;             // updates in a row GGPO held after the result
	std::optional<BattleResult> result_;     // taken, not yet handed over
	std::optional<Ending> ending_;           // not yet handed over
	std::vector<netplay::Checkpoint> checkpoints_;
	int nextPaceLine_ = 0;
	unsigned sessions_ = 0;                  // sessions started by this process (the save watch's battle number)
	bool watching_ = false;                  // the save watch has begun this session's battle
};

} // namespace sfxt::battle
