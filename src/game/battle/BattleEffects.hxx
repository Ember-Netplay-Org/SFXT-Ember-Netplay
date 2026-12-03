#pragma once

// The battle's effects under rollback, wired (docs/design/EMBER_EFFECTS_ROLLBACK.md section 9, EMBER_ROLLBACK_CORE.md
// section 4.8): one owner for the Eva pool snapshot (EffectState), the deferred Vfx reclaim (VfxReclaim), the live-only
// decor (PresentationActors' RoleOf) and the guard against stage effects made or freed mid-battle, with the five hooks
// that connect them to the game. Package C5.
//
// The pools live for the process and are opened at the first netplay battle (a failed open is tried again at the next:
// the battle then runs with the game's own effect tick, visible as fast effects, never a desync). Inside a simulated
// frame (UpdateScope, opened by SimFrame around every update) the Vfx containers' reclaim holds dead objects for the
// rollback window and a stage effect made or freed turns the pools off for the battle; outside one (offline battles,
// menus) every hook passes straight to the game. A replayed frame skips the pure decor models (SimFrame says which frames
// replay when it opens the scope). Save is the last step of a frame's save, Restore the last step of a load, after the containers'
// restore has killed the objects born after the frame (design 8.f's order). Effects are presentation: nothing here can
// fail a save or a load. Game thread only. Includes: Windows and Detours through HookSet.

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <span>
#include <variant>

#include "game/BattleAddresses.hxx"
#include "game/HookSet.hxx"
#include "game/battle/EffectState.hxx"
#include "game/battle/VfxReclaim.hxx"
#include "game/battle/VfxSlots.hxx"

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
	std::size_t held = 0;          // deaths the reclaim still holds
	std::uint32_t reclaimOverflows = 0;
	std::uint32_t killsRepeated = 0;  // reclaims a restore undid whose kill the replay made again (VfxReclaim)
	std::uint32_t slotsUnknown = 0;   // container free-slot stacks a restore could not put back (VfxSlots)
	std::uint32_t stageEffects = 0; // stage effects made or freed inside frames: each forgot the pools' saved frames
};

class BattleEffects {
public:
	BattleEffects() = default;
	~BattleEffects();
	BattleEffects(const BattleEffects&) = delete;
	BattleEffects& operator=(const BattleEffects&) = delete;

	// The five hooks, for the exe image at `image`: the Vfx container's reclaim (vftable slot 14) and a Vfx object's
	// alive getter (slot 15), the update every actor shares, and Lua_Effect_Create and DecorFx_EcbDeleter (the guard).
	// One owner per process: the hooks reach it through one static.
	void InstallInto(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());

	// A netplay battle starts: no death is held, the pools open (once) or forget every saved frame. Empty: the pools
	// are in the battle. `memory` is the game's address space (the tests' window onto theirs).
	std::optional<EffectsOff> BeginBattle(GameMemory memory = {});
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

	// The frame's pools (under the manager's locks) and the containers' free slots (VfxSlots); the frame's pools and
	// free slots back, and the reclaim forgetting the deaths the restore undid (that runs with or without pools: the
	// containers' own restore revived the objects).
	SaveResult Save(std::uint32_t frame, const BattleSystem& s);
	RestoreResult Restore(std::uint32_t frame);

	// The stage effects made or freed inside frames since the last call, oldest first, one per call (the first
	// kStageEffectsReported of a battle; EndBattle counts them all).
	std::optional<StageEffect> TakeStageEffect();
	static constexpr std::size_t kStageEffectsReported = 8;
	// Diagnostics (the lab): the reclaims the game made through the getter so far, the deaths held now, and the
	// container reclaims run outside a simulated frame and the dead objects the getter reported there (unheld).
	// Of the reclaims inside frames, those a job worker ran (not the game thread).
	struct Trace {
		std::uint32_t reclaims = 0, reclaimsOutsideFrames = 0, deadOutsideReclaims = 0, reclaimsOffThread = 0;
		bool operator==(const Trace&) const = default;
	};
	Trace Traced() const;
	std::size_t Held() const;
	// Where the getter's "dead" answers outside a reclaim came from (the lab's hunt for a reclaim path the hold misses):
	// each distinct return address once, and whether the call came inside a simulated update.
	struct DeadCaller {
		std::uintptr_t returnAddress = 0;
		bool inUpdate = false;
		bool gameThread = false;
	};
	static constexpr std::size_t kDeadCallers = 8;
	std::span<const DeadCaller> DeadCallers() const { return {deadCallers_.data(), deadCallerCount_}; }

private:
	static BattleEffects* s_owner;
	static int __fastcall ReclaimShim(void* container, void* edx);
	static int __fastcall AliveShim(void* actor, void* edx);
	static int __fastcall ActorUpdateShim(void* actor, void* edx, float dt);
	friend void __cdecl NoteStageEffectMade();
	friend void __cdecl NoteStageEffectFreed();
	void OnStageEffect(StageEffectChange change);

	std::optional<EffectBuild> build_;     // set by InstallInto
	GameMemory memory_;                    // the address space the pools were opened in
	std::optional<EffectState> pools_;
	VfxReclaim reclaim_;
	VfxSlots slots_;
	std::uint32_t slotsUnknown_ = 0;
	bool updating_ = false;                // inside an UpdateScope
	bool rewindable_ = false;              // and a load may still put the battle back before it
	bool replaying_ = false;               // and the frame replays
	std::array<StageEffect, kStageEffectsReported> stageEffects_{};
	std::uint32_t stageEffectCount_ = 0, stageEffectsTaken_ = 0;
	std::uint32_t frame_ = 0;              // the frame the current update starts from
	// The containers' reclaims run on the job manager's workers, several at once (VfxReclaim.hxx): every member below and
	// reclaim_ are under lock_; which container a thread is reclaiming is the thread's own (BattleEffects.cxx).
	mutable std::mutex lock_;
	unsigned long gameThread_ = 0;         // the thread that opened the current UpdateScope
	std::uint32_t reclaimsOutside_ = 0, deadOutside_ = 0, reclaimsOffThread_ = 0;
	std::array<DeadCaller, kDeadCallers> deadCallers_{};
	std::size_t deadCallerCount_ = 0;
	void NoteDeadCaller(std::uintptr_t returnAddress);

	// The originals: the two slots' entries and the three detours' trampolines (each starts as the function's address).
	void* reclaim_original_ = nullptr;
	void* alive_original_ = nullptr;
	void* actorUpdate_ = nullptr;
};

} // namespace sfxt::game
