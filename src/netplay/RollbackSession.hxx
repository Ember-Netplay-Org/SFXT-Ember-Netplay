#pragma once

// One GGPO session over one BattleGame (docs/design/EMBER_ROLLBACK_CORE.md
// sections 4.3, 4.4 and 5.1), to the rules SF4 Ember settled on
// (NETPLAY_INVARIANTS.md, GGPO_LIFECYCLE.md) in SFV Ember's shape:
//
// * Everything runs on the game thread. GGPO has no threads; every callback
//   runs inside a ggpo_* call this class makes from Start, Step, Poll or Close.
// * One gate model (sf4e::gate::GgpoGateModel) decides whether a frame may
//   advance: the startup gate until RUNNING, a per-frame prediction stall, a
//   latched fatal error. A connection warning never holds the game.
// * No callback closes the session. A failure inside one is latched
//   (sf4e::gate::AbortLatch) and completed once the outermost GGPO call has
//   returned. From the failure on the callbacks are inert: a save hands GGPO
//   the pool's inert token, a load touches nothing, a replayed frame only
//   calls ggpo_advance_frame, so GGPO's frame count never falls short (it
//   exits the process when it does).
// * Saves go into the game's preallocated slots through SavePool; GGPO only
//   holds pointers into the pool.
// * Every frame, live or replayed, runs through PlayFrame: the backend is told
//   whether the game ignores the frame's inputs (ggpo_set_inputs_ignored, so
//   no rollback starts there) and the game gets BattleInputs. AdvanceLive is the
//   one path every live frame runs.
// * Checkpoints (CheckpointLog) are hashed as they are saved and published once
//   confirmed, between GGPO calls. The inputs each frame was played on
//   (InputHistory, noted in PlayFrame, so for every seat and every rollback)
//   are final the same way: what a replay records.
// * ggpo_idle(0) before each local input and from Poll; never a non-zero
//   timeout (the fork sleeps on one). The timesync event is only logged:
//   FramePacer paces from the rift.
// * The disconnect tolerance is the library's (GgpoDisconnectTolerance).
//
// Seats and roles. The seat (SessionSeat.hxx: a fighter, a watcher, the
// synctest, a replay) is chosen once, at Start, and makes the session's role: one
// object that owns everything that differs by seat, the backend it opens,
// its state, its whole step and the parts of a live frame, its poll, its share
// of GGPO's events, which frames it has confirmed, its link's readings. The
// session itself has no seat of its own to branch on.
//   Fighter   GGPO's peer backend: this machine's input in, every fighter's
//             out (two machines, or four at a table of pairs), predicted and
//             rolled back. P1 of a 1v1 also streams every confirmed frame to
//             the room's watchers (WatcherStreams), whose links never touch the
//             fight (RollbackSessionFight.cxx).
//   Watcher   GGPO's spectator backend on P1's stream (docs/design/
//             EMBER_SPECTATE.md, "The watching session"): the same confirmed
//             inputs, so the same states. It saves every frame as a fighter's
//             GGPO does, so the game's presentation keeps its regime, but never
//             loads, and hashes the checkpoints from those saves
//             (RollbackSessionWatch.cxx).
//   SyncTest  GGPO's own synctest backend (RollbackSessionFight.cxx).
//   Replay    no GGPO and no peer (docs/design/EMBER_REPLAYS.md, "Playback"):
//             a replay file's inputs from frame 0 to the last, saved and
//             hashed as a watcher's are, so a match played again reaches the
//             states (and the checkpoints) it reached when it was recorded;
//             then each step answers Ended (RollbackSessionReplay.cxx).
//
// The session's life (Life): closed, live, draining (P1's fight is over and
// the session stays only so its watchers get the frames still on their way),
// failing (a failure latched inside a GGPO call, closed once it returns).
// Only a live session's callbacks reach the game.
//
// The session sets nothing process-wide. GGPO's assertion handler is the
// host's crash path's to set (SFV Ember's rule), and the tests' own.
//
// GGPO callbacks carry no context, so the session making a GGPO call is
// published to them through one scoped static (ActiveScope). Calls never nest
// across sessions, so two sessions in one process (the loopback tests) work.
//
// Where the class lives: RollbackSession.cxx holds its life (Start, Close, a
// failure) and the outer frame (Step, Poll) with the link's readings;
// RollbackSessionCallbacks.cxx holds GGPO's callbacks and what they reach (the
// save pool, a rollback's frames, GGPO's events); each role has its file.

#include "BattleGame.hxx"
#include "CheckpointLog.hxx"
#include "ConfirmedPrompts.hxx"
#include "InputHistory.hxx"
#include "NetplayLog.hxx"
#include "SavePool.hxx"
#include "SessionSeat.hxx"
#include "SfxtInput.hxx"

#include "GgpoTimeline.hxx"
#include "RollbackHud.hxx"
#include "sf4e__GgpoAbortLatch.hxx"
#include "sf4e__GgpoGate.hxx"

#include <ggponet.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sfxt::netplay {

class RollbackSession {
public:
	struct Config {
		Seat seat;
		LogSink log; // "session:" lines, the 15 s "net:" window
	};

	enum class StepResult {
		NoSession,       // not started, or closed
		Waiting,         // synchronizing, or the gate holds the frame
		Advanced,        // one frame ran (and any rollback GGPO asked for)
		PredictionStall, // too far ahead of the other machine (a watcher: P1's next frame has not come); no frame ran
		Skipped,         // GGPO refused this frame for a passing reason (logged)
		Failed,          // the session failed during this step and is closed
		Ended,           // a replay's last recorded frame is played: no frame ran, and none will
	};
	// Why a session ended other than by Close, for the notice the player sees.
	enum class Failure {
		None,
		PeerLeft,    // GGPO dropped the other machine: it went quiet past the tolerance
		CannotSend,  // this machine could not send to the other (GGPO's send-errors)
		GgpoRefused, // a GGPO call failed for good
		StateLost,   // the game could not save or restore faithfully, or the saves ran out
		Aborted,     // the host aborted (Abort)
	};
	// GGPO's time-sync view of the other machines: how many frames each side
	// sees itself behind the other (FramePacer's rift), and the round trip; with
	// more than one other machine, their mean and the longest round trip. Each
	// other fighter's own round trip too, by GGPO player (-1 for this machine's
	// and any not read).
	struct Rift {
		double localFramesBehind = 0, remoteFramesBehind = 0;
		int pingMs = -1;
		std::array<int, kMaxMachines> pingByPlayer = {-1, -1, -1, -1};
	};
	// The link as the library's HUD reads it (LinkSample).
	struct Link {
		bool warning = false;           // GGPO reported a peer interrupted, not every one resumed yet
		bool stalled = false;           // the last step hit GGPO's prediction barrier
		int disconnectCountdownMs = -1; // while warned: time until GGPO drops the peer first interrupted
		int appliedDelay = -1;          // the input delay GGPO took, -1 when it refused it (or the seat has none)
		int pingMs = -1;
		std::array<bool, kMaxMachines> interrupted{}; // by GGPO player: the fighters whose link is interrupted now
	};
	struct Stats {
		std::uint64_t advanced = 0;    // frames Step played
		std::uint64_t rollbacks = 0;   // restores
		std::uint64_t resimulated = 0; // frames replayed after them
		std::uint64_t stalls = 0;      // steps refused at the prediction barrier
		std::uint64_t checkpoints = 0; // published
		int deepest = 0;               // most frames one rollback went back
		std::uint64_t timesyncEvents = 0;
		int timesyncFramesAhead = 0;   // the last event's, logged only
	};
	// A watcher's catching up (SpectatorCatchUp).
	struct CatchUp {
		std::uint64_t caughtUp = 0; // frames played beyond one per step
		int largestBacklog = 0;     // most frames received and not played yet
	};

	explicit RollbackSession(BattleGame& game);
	~RollbackSession();
	RollbackSession(const RollbackSession&) = delete;
	RollbackSession& operator=(const RollbackSession&) = delete;

	// Starts the seat's backend (the game's save slots first). False with the
	// reason in *error, and no session, when the seat or GGPO refuses.
	bool Start(const Config& config, std::string* error);
	// One outer battle frame: pumps the network, adds the local input (this
	// machine's pads and prompt word, as the battle composed them) and plays at
	// most one frame, plus whatever rollback GGPO asks for; then the game's
	// AfterFrame once it played one.
	StepResult Step(const SfxtInput& local);
	// Pumps the network only (the frame end, or a frame the host holds).
	void Poll();
	// Ends the session as failed (Failure::Aborted): at once, or once the GGPO
	// call on the stack has returned.
	void Abort(std::string_view reason);
	// Ends the session. Never from a callback (it then aborts instead).
	void Close();
	// Forgets the last session's run (its failure, frame and totals), which Close keeps: a new match reads none of the
	// one before it. Only with no session live.
	void Forget();

	// Open: live, draining, or failing until the GGPO call on the stack returns.
	bool Live() const { return life_ != Life::Closed; }
	bool Running() const { return Live() && run_.gate.phase == sf4e::gate::PHASE_RUNNING; }
	// Restore the latest eligible state at or before target together with its file cursor.
	std::optional<int> RestoreReplay(int target);
	bool Failed() const { return run_.failure != Failure::None; }
	Failure GetFailure() const { return run_.failure; }
	std::string_view FailureReason() const { return run_.failureReason; }
	// The GGPO frame the game holds the state of, so the input the next Step
	// plays. Kept after Close until the next Start.
	int Frame() const { return run_.timeline.Held() < 0 ? 0 : run_.timeline.Held(); }
	// A rematch hold let go at the last gate played (PromptGates::Over): this machine sends no rematch bits any more.
	bool PromptOver() const { return run_.gates.Over(); }
	// The last frame whose inputs are final, or -1: GGPO's last frame every
	// machine has given; for a watcher or a replay, the last one it played; the
	// synctest confirms none.
	int LastConfirmedFrame() const;
	// The synchronised inputs, prompt bits included, of the newest frame played.
	const FrameInputs& LastInputs() const { return run_.lastInputs; }
	std::optional<Rift> ReadRift() const;
	Link LinkState() const;
	// The deepest rollback of the last second (sf4e::RollbackHud, SF4's window).
	unsigned RecentRollbackFrames() const;
	// The session's restores and replayed frames; kept until the next Start.
	sf4e::RollbackHud::Totals RollbackTotals() const { return run_.hud.Session(); }
	// The oldest confirmed checkpoint not taken yet, in frame order, with its part sums.
	std::optional<HashedCheckpoint> TakeConfirmedCheckpoint() { return run_.checkpoints.Take(); }
	// Each frame's synchronised inputs (pads and prompt word), final once confirmed (a replay's frames); kept after Close
	// until the next Start.
	const InputHistory& Inputs() const { return run_.inputs; }

	const Stats& GetStats() const { return run_.stats; }

	// The seat the last Start took; kept after Close until the next Start.
	const Seat& SessionSeat() const { return config_.seat; }
	bool Watching() const { return std::holds_alternative<WatcherSeat>(config_.seat); }
	// A watcher's frames received from P1 and not played yet; -1 when not a
	// live watching session.
	int WatchedBacklog() const;
	// A watcher's catching up so far; none for another seat.
	std::optional<CatchUp> WatcherCatchUp() const;
	// P1's watcher streams still served.
	std::size_t ServedWatchers() const;
	// The match slots of the watchers P1 dropped or lost since the last call.
	std::vector<std::size_t> TakeDroppedWatchers();
	// P1's fight is over: the session drains, staying only so its watchers get
	// the frames still on their way; the other fighter leaving is expected,
	// and GGPO's callbacks no longer reach the game. Close ends it. False (and
	// nothing changes) when no watcher is served, or the session is not live.
	bool DrainWatchers();
	bool Draining() const { return life_ == Life::Draining; }

private:
	class ActiveScope; // RollbackSession.cxx
	static RollbackSession* s_active;
	static RollbackSession& Active();
	static std::uint64_t NowMs();

	// GGPO's callbacks (RollbackSessionCallbacks.cxx).
	static bool __cdecl OnBeginGame(const char*);
	static bool __cdecl OnSave(unsigned char** buffer, int* len, int* checksum, int frame);
	static bool __cdecl OnLoad(unsigned char* buffer, int len);
	static bool __cdecl OnLogState(char*, unsigned char*, int);
	static void __cdecl OnFree(void* buffer);
	static bool __cdecl OnAdvance(int flags);
	static bool __cdecl OnEvent(GGPOEvent* info);
	static GGPOSessionCallbacks Callbacks();
	// Their bodies. SaveFrame returns GGPO's buffer for the save.
	unsigned char* SaveFrame(int frame, int* checksum);
	bool LoadFrame(const unsigned char* buffer);
	void FreeBuffer(const void* buffer);
	void AdvanceFromRollback();
	void Event(const GGPOEvent& info);

	// The seat's part of the session (see the header comment). A role holds its
	// own state and reaches the session it was made for through the frame
	// machinery below; it lives from the Start that made it until the next
	// Start (or Forget), so what it read stays readable after Close.
	class Role {
	public:
		explicit Role(RollbackSession& session) : s_(session) {}
		virtual ~Role() = default;
		Role(const Role&) = delete;
		Role& operator=(const Role&) = delete;

		// Opens the backend (into the session's GGPO handle): null, or why it refused.
		virtual const char* Open(GGPOSessionCallbacks& callbacks) = 0;
		// The session is live: the start's line.
		virtual void Started() = 0;
		// A whole step: what runs before the frame, the frame (AdvanceLive), what a watcher does when it is behind.
		virtual StepResult Step(const SfxtInput& local) = 0;
		// A live frame's parts, each answering nothing to go on or the result that ends the step: before its inputs are
		// read; the frame itself, played on the inputs the role has for it (PlayFrame on a backend's synchronised inputs,
		// PlayRecorded on a replay's record); and after the game played frame `frame` (the backend's advance, and any save
		// it does not make).
		virtual std::optional<StepResult> Begin(const SfxtInput& local) = 0;
		virtual std::optional<StepResult> Play() = 0;
		virtual std::optional<StepResult> End(int frame) = 0;
		// Tells the backend whether the game ignores this frame's inputs; a backend that never predicts needs no word.
		virtual void TellInputsIgnored(bool) {}
		// The frame end's poll.
		virtual void Poll() = 0;
		// GGPO's event as this role sees it first: true when the event is the role's alone (the session's common
		// handling then skips it).
		virtual bool TakeEvent(const GGPOEvent&) { return false; }
		// The last frame whose inputs are final, or -1.
		virtual int LastConfirmed() const = 0;
		// Whether every machine's input for `frame` has come; a role whose inputs are all its own, or never predicted, has
		// them.
		virtual bool InputsIn(int) const { return true; }
		// GGPO saved `frame` into `slot`: its checkpoint hashed when one is due (the synctest: GGPO's checksum).
		virtual void Saved(int slot, int frame, int* checksum);
		// Why GGPO may not load a save in this role; null: it may.
		virtual const char* RefusesLoad() const { return nullptr; }
		// The session closed: the role's own close line, if it has one.
		virtual void Closed() const {}
		// Readings a seat without them answers with none.
		virtual std::optional<Rift> ReadRift() const { return std::nullopt; }
		// By GGPO player: the fighters whose link GGPO reports interrupted and not yet resumed.
		virtual std::array<bool, kMaxMachines> Interrupted() const { return {}; }
		virtual int AppliedDelay() const { return -1; }
		virtual int Backlog() const { return -1; }
		virtual std::optional<CatchUp> Catching() const { return std::nullopt; }
		virtual std::size_t ServedWatchers() const { return 0; }
		virtual std::vector<std::size_t> TakeDroppedWatchers() { return {}; }

	protected:
		RollbackSession& s_;
	};
	class GgpoPlayRole; // RollbackSessionFight.cxx: what the two below share (GGPO's predicting backends)
	class FighterRole;  // RollbackSessionFight.cxx
	class SyncTestRole; // RollbackSessionFight.cxx
	class WatcherRole;  // RollbackSessionWatch.cxx
	class ReplayRole;   // RollbackSessionReplay.cxx
	static std::unique_ptr<Role> FighterFor(RollbackSession& session, const FighterSeat& seat);
	static std::unique_ptr<Role> SyncTestFor(RollbackSession& session, const SyncTestSeat& seat);
	static std::unique_ptr<Role> WatcherFor(RollbackSession& session, const WatcherSeat& seat);
	static std::unique_ptr<Role> ReplayFor(RollbackSession& session, const ReplaySeat& seat);
	std::unique_ptr<Role> RoleFor(const Seat& seat);

	// The frame machinery the roles share.
	// One live frame from the role: nothing when it was played, else the result that ends the step.
	std::optional<StepResult> AdvanceLive(const SfxtInput& local);
	// ggpo_synchronize_input into `synced`: the seat's playing machines' inputs (MachinesOf), the rest zero.
	GGPOErrorCode Synchronize(FrameInputs& synced);
	// One frame on the synchronised inputs, live or replayed.
	void PlayFrame(const FrameInputs& synced, FramePass pass);
	// One frame as a replay recorded it: the game gets exactly the frame that was played.
	void PlayRecorded(const FrameRecord& record, FramePass pass, bool practice = false);
	// What every pass shares: the frame recorded as played, then handed to the game.
	void PlayResolved(const BattleFrame& played, FramePass pass);
	// The save of each frame a role that never rolls back plays, which no GGPO
	// backend makes for it: state `frame` into the slots in turn, its checkpoint
	// hashed when one is due (RollbackSessionCallbacks.cxx).
	bool SaveForward(int frame);
	// Back to state `frame` as SaveForward kept it, counted as a rollback: a replay's late side (ReplaySeat::late). The
	// frame must be one of the last SavePool::kSlots saved.
	bool LoadForward(int frame);
	// What every load shares: state `frame` from save slot `slot`, counted as a rollback (stats, window, HUD).
	bool LoadSaved(int frame, int slot);
	void NoteLoad(int depth);
	// A frame replayed after a rollback, counted (stats, HUD).
	void Resimulated();
	// ggpo_idle(0); false when a failure latched inside it closed the session.
	bool Idle(int diagOp);
	// How a step ends after a GGPO call that returned `result`, or nothing when
	// it goes on. A failure latched inside the call is completed first.
	std::optional<StepResult> Refusal(GGPOErrorCode result, const char* call, int diagCallSite);
	// After the GGPO calls of a Step or Poll: confirmed checkpoints and inputs, the window.
	void AfterGgpoCalls(double stepMs);
	// The callbacks touch nothing of the game: the session is not live (failing, or draining for P1's watchers).
	bool Inert() const { return life_ != Life::Live; }

	void Fail(Failure kind, std::string_view reason);
	// Fails with the game's StateFailure, if it has one; true when it did.
	bool FailedByGame();
	bool DrainPendingAbort();
	void CloseNow();

	// The 15 s "net:" line: what changed since the window started.
	struct Window {
		std::uint64_t startMs = 0;
		Stats atStart;
		int deepest = 0;
		double slowestStepMs = 0;
	};
	void LogWindow(std::uint64_t nowMs);

	enum class Life { Closed, Live, Draining, Failing };

	BattleGame& game_;
	Config config_;
	std::unique_ptr<Role> role_;
	Life life_ = Life::Closed;
	GGPOSession* session_ = nullptr; // the role's GGPO backend, while one is open
	SavePool pool_;
	// What every seat's session keeps, reset as one by Start, and read after
	// Close until the next Start (the failure, the frame, the totals).
	struct Run {
		sf4e::gate::GgpoGateModel gate{};
		sf4e::gate::AbortLatch latch;
		sf4e::statehash::GgpoTimeline timeline;
		CheckpointLog checkpoints;
		InputHistory inputs;
		mutable sf4e::RollbackHud hud; // Recent() drops the bursts that expired
		Stats stats;
		Window window;
		FrameInputs lastInputs{};
		SentPrompts sent;            // this machine's prompt words by the frame they play on (ConfirmedPrompts.hxx)
		PromptGates gates;           // shared by fighters, spectators and resimulation; files use PlayRecorded
		int heldFrame = -1;          // the frame whose input is sent and which waits for the other machine's
		Failure failure = Failure::None;
		std::string failureReason;
		int disconnectTimeoutMs = 0; // the open interruption's, 0 when none
	};
	Run run_;
};

} // namespace sfxt::netplay
