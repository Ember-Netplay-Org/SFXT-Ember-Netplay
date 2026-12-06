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
// * Every frame, live or replayed, runs through PlayFrame: GGPO is told
//   whether the game ignores the frame's inputs (ggpo_set_inputs_ignored, so
//   no rollback starts there) and the game gets GameInputs. A live frame's
//   inputs come from a FrameSource (the peers through GGPO, or P1's watcher
//   stream); AdvanceLive is the one path every source runs.
// * Checkpoints (CheckpointLog) are hashed as they are saved and published once
//   GGPO has confirmed them, between GGPO calls. The inputs each frame was
//   played on (InputHistory, noted in PlayFrame, so for every source and
//   every rollback) are final the same way: what a replay records.
// * ggpo_idle(0) before each local input and from Poll; never a non-zero
//   timeout (the fork sleeps on one). The timesync event is only logged:
//   FramePacer paces from the rift.
// * The disconnect tolerance is the library's (GgpoDisconnectTolerance).
// * Watchers (docs/design/EMBER_SPECTATE.md, "Who streams"): P1 streams every confirmed frame
//   to the room's watchers (WatcherStreams), whose links never touch the
//   fight. A watching session (Mode::Watch) plays that stream: the same
//   confirmed inputs, so the same states. It saves every frame as a fighter's
//   GGPO does, so the game's presentation keeps its regime, but never loads,
//   and it hashes the checkpoints from those saves (RollbackSessionWatch.cxx;
//   docs/design/EMBER_SPECTATE.md, "The watching session").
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
// save pool, a rollback's frames, GGPO's events).

#include "BattleGame.hxx"
#include "CheckpointLog.hxx"
#include "InputHistory.hxx"
#include "NetplayLog.hxx"
#include "SavePool.hxx"
#include "SfxtInput.hxx"
#include "WatcherStreams.hxx"

#include "GgpoTimeline.hxx"
#include "RollbackHud.hxx"
#include "sf4e__GgpoAbortLatch.hxx"
#include "sf4e__GgpoGate.hxx"
#include "SpectatorPolicy.hxx"

#include <ggponet.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sfxt::netplay {

class RollbackSession {
public:
	struct Endpoint {
		std::string host; // dotted IPv4: GGPO takes nothing else
		std::uint16_t port = 0;
	};
	struct Config {
		int localPlayer = 0; // GGPO player index of this machine (0 = P1)
		int players = kMaxMachines;
		std::uint16_t localPort = 0;
		std::array<Endpoint, kMaxMachines> remotes{}; // by player index; the local one unused
		int inputDelay = 2;                           // frames, 0 .. sf4e::InputDelayWireCeiling
		// GgpoSyncTest: GGPO's own synctest backend replays syncTestDistance
		// frames every frame and compares the saves' Local hashes; a smoke of
		// the real callback path (SyncTester is the synctest proper). All
		// players are local, and the remotes, the delay and the tolerance do
		// not apply.
		// Watch: this machine watches; remotes[0] is P1, whose stream it plays.
		// The local player, the delay and the watchers do not apply.
		enum class Mode { Peer, GgpoSyncTest, Watch } mode = Mode::Peer;
		int syncTestDistance = 0;
		// P1 of a peer session also streams to these (P2 ignores them), and
		// waits this long for one to synchronize once a fighter has.
		std::vector<WatcherStreams::Watcher> watchers;
		std::uint64_t watcherSyncDeadlineMs = sf4e::SpectatorPolicy::SyncDeadlineMs;
		LogSink log; // "session:" lines, the 15 s "net:" window
	};

	enum class StepResult {
		NoSession,       // not started, or closed
		Waiting,         // synchronizing, or the gate holds the frame
		Advanced,        // one frame ran (and any rollback GGPO asked for)
		PredictionStall, // too far ahead of the other machine (a watcher: P1's next frame has not come); no frame ran
		Skipped,         // GGPO refused this frame for a passing reason (logged)
		Failed,          // the session failed during this step and is closed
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
	// GGPO's time-sync view of the other machine: how many frames each side
	// sees itself behind the other (FramePacer's rift), and the round trip.
	struct Rift {
		double localFramesBehind = 0, remoteFramesBehind = 0;
		int pingMs = -1;
	};
	// The link as the library's HUD reads it (LinkSample).
	struct Link {
		bool warning = false;           // GGPO reported the peer interrupted, not yet resumed
		bool stalled = false;           // the last step hit GGPO's prediction barrier
		int disconnectCountdownMs = -1; // while warned: time until GGPO drops the peer
		int appliedDelay = -1;          // the input delay GGPO took, -1 when it refused it
		int pingMs = -1;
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
		std::uint64_t caughtUp = 0;    // a watcher's frames played beyond one per step (SpectatorCatchUp)
		int largestBacklog = 0;        // a watcher's most frames received and not played yet
	};

	explicit RollbackSession(BattleGame& game);
	~RollbackSession();
	RollbackSession(const RollbackSession&) = delete;
	RollbackSession& operator=(const RollbackSession&) = delete;

	// Starts GGPO (the game's save slots first). False with the reason in
	// *error, and no session, when the config or GGPO refuses.
	bool Start(const Config& config, std::string* error);
	// One outer battle frame: pumps the network, adds the local input and plays
	// at most one frame, plus whatever rollback GGPO asks for; then the game's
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

	bool Live() const { return session_ != nullptr; }
	bool Running() const { return session_ && run_.gate.phase == sf4e::gate::PHASE_RUNNING; }
	bool Failed() const { return run_.failure != Failure::None; }
	Failure GetFailure() const { return run_.failure; }
	std::string_view FailureReason() const { return run_.failureReason; }
	// The GGPO frame the game holds the state of, so the input the next Step
	// plays. Kept after Close until the next Start.
	int Frame() const { return run_.timeline.Held() < 0 ? 0 : run_.timeline.Held(); }
	// GGPO's last frame whose inputs every machine has given, or -1. A
	// watcher plays only such frames: the last one it played.
	int LastConfirmedFrame() const;
	// The synchronised inputs, prompt bits included, of the newest frame played.
	const FrameInputs& LastInputs() const { return run_.lastInputs; }
	std::optional<Rift> ReadRift() const;
	Link LinkState() const;
	// The deepest rollback of the last second (sf4e::RollbackHud, SF4's window).
	unsigned RecentRollbackFrames() const;
	// The session's restores and replayed frames; kept until the next Start.
	sf4e::RollbackHud::Totals RollbackTotals() const { return run_.hud.Session(); }
	// The oldest confirmed checkpoint not taken yet, in frame order.
	std::optional<Checkpoint> TakeConfirmedCheckpoint() { return run_.checkpoints.Take(); }
	// The inputs the game got on each frame, final once confirmed (a replay's frames); kept after Close until the next
	// Start.
	const InputHistory& Inputs() const { return run_.inputs; }
	const Stats& GetStats() const { return run_.stats; }

	// Watchers (docs/design/EMBER_SPECTATE.md, "Who streams").
	bool Watching() const { return config_.mode == Config::Mode::Watch; }
	// A watcher's frames received from P1 and not played yet; -1 when not a
	// live watching session.
	int WatchedBacklog() const;
	// P1's watcher streams still served.
	std::size_t ServedWatchers() const { return session_ ? run_.watchers.Count() : 0; }
	// The match slots of the watchers P1 dropped or lost since the last call.
	std::vector<std::size_t> TakeDroppedWatchers() { return run_.watchers.TakeDropped(); }
	// P1's fight is over and the session stays only so its watchers get the
	// frames still on their way: the other fighter leaving is expected, and
	// GGPO's callbacks no longer reach the game. Close ends it.
	void KeepForWatchers();
	bool KeptForWatchers() const { return session_ && run_.keptForWatchers; }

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

	// Start's GGPO half for each mode: null, or why GGPO refused.
	const char* StartPeer(GGPOSessionCallbacks& callbacks);
	const char* StartSyncTest(GGPOSessionCallbacks& callbacks);
	// Where a live frame's inputs come from. The fight's source is GGPO's peer
	// backend (and its synctest); a watcher's is P1's stream, which it plays
	// without predicting or loading. A source owns everything that differs
	// (what runs before the inputs are read, how a missing frame ends the step,
	// what follows the frame), so AdvanceLive has no mode of its own. Recorded
	// frames (a replay player) are a third source. A source holds no state of
	// its own: the session's Run does.
	class FrameSource {
	public:
		virtual ~FrameSource() = default;
		// A whole step: what runs before the frame, the frame (AdvanceLive), what a watcher does when it is behind.
		virtual StepResult Step(RollbackSession& session, const SfxtInput& local) const = 0;
		// Before the frame's inputs are read, and the frame's inputs. Nothing: go on; else the result that ends the step.
		virtual std::optional<StepResult> Begin(RollbackSession& session, const SfxtInput& local) const = 0;
		virtual std::optional<StepResult> Inputs(RollbackSession& session, FrameInputs& synced) const = 0;
		// Tells the backend whether the game ignores this frame's inputs; a source with no backend to tell does nothing.
		virtual void TellInputsIgnored(RollbackSession&, bool) const {}
		// After the game played frame `frame`: the backend's advance, and any save it does not make.
		virtual std::optional<StepResult> End(RollbackSession& session, int frame) const = 0;
	};
	class PeerFrames;    // RollbackSession.cxx
	class WatchedFrames; // RollbackSessionWatch.cxx
	static const FrameSource& PeerSource();
	static const FrameSource& WatchedSource();
	const FrameSource& Source() const { return Watching() ? WatchedSource() : PeerSource(); }
	// One live frame from `source`: nothing when it was played, else the
	// result that ends the step.
	std::optional<StepResult> AdvanceLive(const FrameSource& source, const SfxtInput& local);
	// The watching session's start (RollbackSessionWatch.cxx) and the save of
	// each frame it plays, which GGPO's spectator backend does not make.
	const char* StartWatch(GGPOSessionCallbacks& callbacks);
	bool SaveWatched(int frame);
	// The callbacks touch nothing of the game: the session failed, or is kept
	// only for P1's watchers.
	bool Inert() const { return Failed() || run_.keptForWatchers; }
	// One frame on GGPO's synchronised inputs, live or replayed.
	void PlayFrame(const FrameInputs& synced, FramePass pass);
	// ggpo_idle(0); false when a failure latched inside it closed the session.
	bool Idle(int diagOp);
	// How a step ends after a GGPO call that returned `result`, or nothing when
	// it goes on. A failure latched inside the call is completed first.
	std::optional<StepResult> Refusal(GGPOErrorCode result, const char* call, int diagCallSite);
	// After the GGPO calls of a Step or Poll: confirmed checkpoints, the window.
	void AfterGgpoCalls(double stepMs);

	void Fail(Failure kind, std::string_view reason);
	// Fails with the game's StateFailure, if it has one; true when it did.
	bool FailedByGame();
	bool DrainPendingAbort();
	void CloseNow();
	int RemoteHandle() const;

	// The 15 s "net:" line: what changed since the window started.
	struct Window {
		std::uint64_t startMs = 0;
		Stats atStart;
		int deepest = 0;
		double slowestStepMs = 0;
	};
	void LogWindow(std::uint64_t nowMs);

	BattleGame& game_;
	Config config_;
	GGPOSession* session_ = nullptr;
	SavePool pool_;
	// Everything one session keeps, reset as one by Start, and read after
	// Close until the next Start (the failure, the frame, the totals).
	struct Run {
		std::array<GGPOPlayerHandle, kMaxMachines> handles{};
		sf4e::gate::GgpoGateModel gate{};
		sf4e::gate::AbortLatch latch;
		sf4e::statehash::GgpoTimeline timeline;
		CheckpointLog checkpoints;
		InputHistory inputs;
		mutable sf4e::RollbackHud hud; // Recent() drops the bursts that expired
		Stats stats;
		Window window;
		FrameInputs lastInputs{};
		Failure failure = Failure::None;
		std::string failureReason;
		int appliedDelay = -1;
		int disconnectTimeoutMs = 0; // the open interruption's, 0 when none
		WatcherStreams watchers;                // P1's
		sf4e::SpectatorStreamWatch streamWatch; // a watcher's: P1's stream must start running in time
		bool keptForWatchers = false;
	};
	Run run_;
};

} // namespace sfxt::netplay
