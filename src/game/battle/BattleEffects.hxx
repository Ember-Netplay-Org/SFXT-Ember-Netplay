#pragma once

// The battle's effects under rollback, wired (docs/design/EMBER_EFFECTS_ROLLBACK.md section 9, EMBER_ROLLBACK_CORE.md
// section 4.8): one owner for the Eva pool snapshot (EffectState) and the sword trails' (TraceState), the deferred Vfx
// reclaim (VfxReclaim), the containers'
// bookkeeping (VfxBookkeeping), the Vfx objects' links to their effects (VfxEffectLinks), the live-only presentation
// actors (PresentationActors: the decor and the stage's own script, the source of the stage effects) and the guard
// against stage effects made or freed mid-battle, with the eight hooks that connect them to the game. Package C5.
//
// The pools live for the process and are opened at the first netplay battle (a failed open is tried again at the next:
// the battle then runs with the game's own effect tick, visible as fast effects, never a desync). Inside a simulated
// frame (UpdateScope, opened by SimFrame around every update) the Vfx containers' reclaim holds dead objects for the
// rollback window and a stage effect made or freed turns the pools off for the battle; outside one (offline battles,
// menus) every hook passes straight to the game. A replayed frame skips the presentation actors: the decor models and
// the stage's script, its update, its signals and its messages (SimFrame says which frames replay when it opens the
// scope). Save is the last step of a frame's save, Restore the last step of a load, after the containers'
// restore has killed the objects born after the frame (design 8.f's order). Effects are presentation: nothing here can
// fail a save or a load.
//
// Game thread only. SimFrame runs every driven update's job lists on the game thread (the job scheduler's worker
// switch; BattleStack refuses an address table without the scheduler), so the reclaim and alive hooks of a driven
// update run there, and a hook called on any other thread is outside every driven update: it passes straight to the
// game (and is told to the lab's trace). No lock. Includes: Windows and Detours through HookSet.

#include <string>
#include <array>
#include <cstddef>
#include <cstdint>
#include <atomic>
#include <optional>
#include <variant>

#include "game/BattleAddresses.hxx"
#include "game/HookSet.hxx"
#include "game/battle/EffectState.hxx"
#include "game/battle/TraceState.hxx"
#include "game/battle/VfxReclaim.hxx"
#include "game/battle/VfxBookkeeping.hxx"
#include "game/battle/VfxEffectLinks.hxx"

namespace sfxt::game {

// Why a battle has no pool snapshot: the hooks were never installed (no build table), or the pools did not open.
enum class EffectsOff { NotInstalled, WrongVftable, PoolsNotMade, PoolLayout, FreeStackCorrupt };
const char* Describe(EffectsOff why);

// A stage (DecorFx) effect made (Lua Effect.Create) or freed (DecorFx_EcbDeleter) inside a frame a load can reach behind:
// which, in which update (the frame its saved state starts from), and whether that update replayed.
enum class StageEffectChange : std::uint8_t { Made, Freed };
struct StageEffect {
	StageEffectChange change;
	std::uint32_t frame;
	bool replaying;
};

// What a battle's effects did, for its end line.
struct EffectsReport {
	EffectStateStats pools;        // zero without pools
	TraceStateStats traces;        // the sword trails' engine (TraceState); zero without it
	bool tracesOpen = false;       // the trails' engine opened for the battle
	std::size_t held = 0;          // deaths the reclaim still holds
	std::uint32_t reclaimOverflows = 0;
	std::uint32_t passesUnheld = 0; // reclaims whose lists did not walk: run with nothing held (VfxReclaimPass)
	OwedKillCounts owedKills;         // reclaims a restore undid, by what the replay did with each (VfxReclaim)
	VfxBookkeepingRestore books;      // the containers' bookkeeping the restores put back, and left as it was (VfxBookkeeping)
	VfxEffectLinksRestore links;      // the Vfx objects' effect links the restores put back (VfxEffectLinks)
	std::uint32_t stageEffects = 0; // stage effects made or freed inside frames (their entries are the stage's)

	// The battle's "effects:" end lines: the Eva pools and the Vfx containers, then the visuals' links and requests and the
	// trails.
	std::string Line() const;
	std::string VisualsLine() const;
};

class BattleEffects {
public:
	BattleEffects() = default;
	~BattleEffects();
	BattleEffects(const BattleEffects&) = delete;
	BattleEffects& operator=(const BattleEffects&) = delete;

	// The eight hooks, for the exe image at `image`: the Vfx container's reclaim (vftable slot 14) and a Vfx object's
	// alive getter (slot 15), the update every actor shares, Lua_Effect_Create and DecorFx_EcbDeleter (the guard), and the
	// stage script's update, signal post and message handler.
	// One owner per process: the hooks reach it through one static.
	void InstallInto(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());

	// A netplay battle starts: no death is held, the pools open (once) or forget every saved frame, every live entry is
	// the stage's and the stage draws its own seeds (EffectState::BeginBattle), and the manager's
	// random seed (each new effect's own seed, so every particle's spread) starts from the battle's `seed`, so both
	// machines draw the same particles and a replay can be compared with its first play bit for bit. Empty: the pools
	// are in the battle. `memory` is the game's address space (the tests' window onto theirs).
	std::optional<EffectsOff> BeginBattle(std::uint32_t seed, GameMemory memory = {});
	// The manager's seed a battle with `seed` starts from (never 0).
	static std::uint32_t EffectSeed(std::uint32_t seed) { return (seed * 0x9E3779B1u ^ 0x45564121u) | 1u; }
	// The stage's own stream (EffectState::BeginBattle), apart from the Vfx effects'.
	static std::uint32_t StageSeed(std::uint32_t seed) { return (seed * 0x85EBCA77u ^ 0x53544147u) | 1u; }
	// The battle's netplay ends: what it did. Nothing is held after it.
	EffectsReport EndBattle();

	// Around every simulated update, live or replayed: `frame` is the GGPO frame whose saved state it starts from.
	class UpdateScope {
	public:
		// `rewindable`: a load may still put the battle back before this frame (SimStep::rewindable).
		UpdateScope(BattleEffects& effects, std::uint32_t frame, bool replaying, bool rewindable = true);
		~UpdateScope();
		UpdateScope(const UpdateScope&) = delete;
		UpdateScope& operator=(const UpdateScope&) = delete;

	private:
		BattleEffects& effects_;
	};

	// The frame's pools (under the manager's locks), the trails' engine (under its lock), the containers' bookkeeping
	// (VfxBookkeeping) and the objects' links to their effects (VfxEffectLinks); the frame's pools, trails and bookkeeping
	// back, each visual's links back when its engine came back, and the
	// reclaim forgetting the deaths the restore undid (that runs with or without pools: the containers' own restore revived
	// the objects). `times`, when given, takes each part's milliseconds (the depth-8 budget's breakdown).
	struct SaveTimes {
		double books = 0, links = 0, traces = 0, pools = 0;
	};
	SaveResult Save(FrameKey key, const BattleSystem& s, SaveTimes* times = nullptr);
	// The first step of a load, before the mementos' restore: the saved frame's Vfx objects stamped with the next
	// update's clock are kept by the containers' restore (VfxBookkeeping::KeepLateStamped). How many (also LateKept).
	int BeforeRestore(std::uint32_t frame);
	int LateKept() const { return lateKept_; } // the last load's
	// The lab: a digest of the pools saved for `frame` (EffectState::SavedDigest), empty without pools.
	std::optional<EffectState::Digest> PoolDigest(std::uint32_t frame) const { return pools_ ? pools_->SavedDigest(frame) : std::nullopt; }
	// The pool snapshot, null without pools (the orphan audit's stage owner).
	const EffectState* Pools() const { return pools_ ? &*pools_ : nullptr; }
	RestoreResult Restore(std::uint32_t frame);

	// A long seek must never resurrect an expired effect or shared owner. Only an empty set of
	// actor-owned visuals permits starting a fresh effects history after the native restore.
	static bool EmptyForReplay(const BattleSystem& system);
	void RestartReplayEffects() { reclaim_.Clear(); lateKept_ = 0; }

	// The stage effects made or freed inside frames since the last call, oldest first, one per call (the first
	// kStageEffectsReported of a battle; EndBattle counts them all).
	std::optional<StageEffect> TakeStageEffect();
	static constexpr std::size_t kStageEffectsReported = 8;
	// Diagnostics (the lab): the reclaims made through the hold so far and the deaths held now; and an observer of the
	// events no battle acts on (null in player builds; called from whichever thread meets them).
	std::uint32_t Reclaims() const;
	std::size_t Held() const;
	class Trace {
	public:
		// The getter answered "dead" outside a reclaim: from `returnAddress`, inside a simulated update or not, on the
		// thread that runs the updates or another.
		virtual void DeadOutsideReclaim(std::uintptr_t returnAddress, bool inUpdate, bool gameThread) = 0;
		// A container's reclaim ran outside every simulated update, or inside one on another thread than the update's.
		virtual void Reclaim(bool inUpdate, bool gameThread) = 0;

	protected:
		~Trace() = default;
	};
	void SetTrace(Trace* trace) { trace_ = trace; }
	// The lab's coverage: every signal (Field vf23) and message (the field's message handler) the battle posts to the stage
	// on a live frame, as the game passes it.
	enum class StagePost : std::uint8_t { Signal, Message };
	class SignalWatch {
	public:
		virtual void Posted(StagePost kind, const void* what) = 0;

	protected:
		~SignalWatch() = default;
	};
	void SetSignalWatch(SignalWatch* watch) { signalWatch_ = watch; }

private:
	static BattleEffects* s_owner;
	static int __fastcall ReclaimShim(void* container, void* edx);
	static int __fastcall AliveShim(void* actor, void* edx);
	OwedKill RepeatKill(VfxContainer container, VfxIncarnation owed);
	void OpenTraces();
	static int __fastcall ActorUpdateShim(void* actor, void* edx, float dt);
	static int __fastcall FieldUpdateShim(void* field, void* edx);
	static int __fastcall FieldSignalShim(void* field, void* edx, void* signal);
	static int __fastcall FieldMessageShim(void* field, void* edx, void* message);
	bool Replaying() const; // inside a simulated update that replays
	friend void __cdecl NoteStageEffectMade();
	friend void __cdecl NoteStageEffectFreed();
	void OnStageEffect(StageEffectChange change);
	class LiveOnlyEntries;

	std::optional<EffectBuild> build_;     // set by InstallInto
	GameMemory memory_;                    // the address space the pools were opened in
	std::optional<EffectState> pools_;
	std::optional<TraceState> traces_;     // the sword trails' engine, opened with the pools
	VfxReclaim reclaim_;
	VfxBookkeeping books_;
	VfxBookkeepingRestore booksTotal_;
	VfxEffectLinks links_;
	VfxEffectLinksRestore linksTotal_;
	int lateKept_ = 0;
	// The simulated update in progress (UpdateScope), read on the game thread only (Driven).
	struct UpdateFrame {
		std::uint32_t frame; // the frame whose saved state it starts from
		bool replaying;      // the frame replays
		bool rewindable;     // a load may still put the battle back before it
	};
	std::optional<UpdateFrame> update_;
	// The driven update in progress when called on the game thread; null outside one and on every other thread.
	const UpdateFrame* Driven() const;
	// The two words a hook on another thread reads: the battle's thread (set by BeginBattle, read by every hook to tell
	// its own thread from the battle's) and whether an update is in progress (for the trace).
	std::atomic<unsigned long> gameThread_{0};
	std::atomic<bool> inUpdate_{false};
	VfxReclaimPass pass_;                // the container the game thread is reclaiming inside a driven update
	std::array<StageEffect, kStageEffectsReported> stageEffects_{};
	std::uint32_t stageEffectCount_ = 0, stageEffectsTaken_ = 0;
	Trace* trace_ = nullptr;
	SignalWatch* signalWatch_ = nullptr;
	std::uint32_t passesUnheld_ = 0;

	// The originals: the two slots' entries and the six detours' trampolines (each starts as the function's address).
	void* reclaim_original_ = nullptr;
	void* alive_original_ = nullptr;
	void* actorUpdate_ = nullptr;
	void* fieldUpdate_ = nullptr;
	void* fieldSignal_ = nullptr;
	void* fieldMessage_ = nullptr;
};

} // namespace sfxt::game
