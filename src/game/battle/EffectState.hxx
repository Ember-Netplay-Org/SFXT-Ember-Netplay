#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

#include "EffectBuild.hxx"
#include "GameMemory.hxx"

// The Eva effect state as part of the rollback state (docs/design/EMBER_EFFECTS_ROLLBACK.md 4.2, 8 and 9): the three
// pools of SFxT's one XG::Eva::EmEffect manager (effects, nodes, elements), their free stacks and counts, the live-effect
// list header and the manager's random seed, saved with every frame and written back on a restore. USF4 Ember gets the
// same from the game's own effect mementos; SFxT has none (section 2.3), so this copies the pools' memory.
//
// Why a byte copy is exact (section 8.f): a pool entry holds pool addresses, manager addresses, vftables and raw
// pointers into effect resource data that stays loaded for the whole battle. It holds no reference count, no COM or
// sound handle and no registration, so an effect born after the saved frame vanishes on a restore without anything to
// release, and an effect that died after it comes back with every pointer still valid. Nothing is created, destroyed or
// retained by Save or Restore; the Vfx objects that own effects are kept consistent by the game's container memento
// (which must run first) and by VfxReclaim.
//
// The stage's own effects (DecorFx, made and freed by the live-only stage script and ticked by live-only DecorFx actors:
// PresentationActors.hxx) share the pools but are presentation: a load must not rewind them, and a replay never makes,
// ticks or frees them. Every entry the live-only code allocates is tagged as the stage's (LiveOnlyScope: the pools' free
// slots compared before and after it; at the battle's start every live entry is the stage's), a free clears the tag, and
// a restore writes back only the saved frame's entries that were not the stage's and keeps the stage's entries as they
// are now: the free stacks and the live list are rebuilt from both. A slot the stage holds now that the saved frame's
// other effects need is a conflict: the restore then leaves the pools live (RestoreResult::StageConflict). Before
// 2026-12-04 any stage effect made or freed in a frame made the pools forget their saved frames, so a load behind it left
// every Vfx effect a frame ahead, ticked again by the replay: effects ended early, objects died early, and the in-game
// synctest stopped on Vfx alive bytes (MSR/0 frame 3977; UWZ makes 75 stage effects a battle).
//
// No allocation after Open; no Win32. The caller holds the manager's three critical sections around Save, Restore and
// the live-only scope's two ends (EvaLocks.hxx).
namespace sfxt::game {

// The manager's layout (EmEffect ctor, vf2, vf5, vf6; design section 1.1).
namespace eva {
constexpr GameAddress kVftable = 0x00;
constexpr GameAddress kPoolCounts = 0x04; // three dwords, copied from EvaApp::vf9's {256, 1024, 2048}
constexpr GameAddress kPools = 0x10;      // three PoolHeaders: effects, nodes, elements
constexpr GameAddress kLiveList = 0x58;   // ListHeader
constexpr GameAddress kNodeLock = 0x6C, kElementLock = 0x84, kEffectLock = 0xD8; // CRITICAL_SECTIONs (EvaLocks.hxx)
constexpr GameAddress kSeed = 0xA0;       // the manager's EmRandom (+0x9C) seed: each new effect's seed

// A pool as the game keeps it: one heap block of capacity entries, then capacity free-stack addresses. Alloc pops
// freeStack[used++], free pushes freeStack[--used], so the free entries are freeStack[used, capacity) and the live
// ones number `used`.
struct PoolHeader {
	GameAddress heap;
	GameAddress elements;
	GameAddress freeStack;
	std::uint32_t capacity;
	std::uint32_t used;
	std::uint32_t peak;
};
static_assert(sizeof(PoolHeader) == 0x18);

// The live-effect list's sentinel: next, prev (self-referencing when empty) and count.
struct ListHeader {
	GameAddress next;
	GameAddress prev;
	std::uint32_t count;
};
static_assert(sizeof(ListHeader) == 12);

struct PoolSpec {
	std::uint32_t entrySize;
	std::uint32_t capacity;
};
constexpr std::size_t kPoolCount = 3;
// In manager order: EmEffectEcb 0xF0 x 256, node 0x50 x 1024, element 0x120 x 2048 (EmEffectPool_Init*, EvaApp::vf9).
constexpr std::array<PoolSpec, kPoolCount> kPoolSpecs{{{0xF0, 256}, {0x50, 1024}, {0x120, 2048}}};

constexpr GameAddress HeaderAt(GameAddress manager, std::size_t pool) {
	return manager + kPools + static_cast<GameAddress>(pool * sizeof(PoolHeader));
}
} // namespace eva

// Live-slot bytes one frame may hold. A busy frame (64 effects, 400 nodes, 1,500 particles) is about 481 KiB and the
// full pools 729 KiB (design 4.2), so 512 KiB keeps the ring at 8.2 MiB while covering every frame short of nearly full
// pools. A frame past it is not saved and its restore leaves the pools as they are (RestoreResult::OverBudget).
constexpr std::size_t kFramePayloadBudget = 512 * 1024;

enum class OpenError {
	WrongVftable,    // not the build's EmEffect
	PoolsNotMade,    // counts differ from {256, 1024, 2048}: EvaApp::vf9 has not run, or another layout
	PoolLayout,      // a pool's capacity or free-stack placement differs from elements + capacity * size
	FreeStackCorrupt // a free entry outside its pool, misaligned or twice on the stack
};

enum class SaveResult {
	Saved,
	OverBudget, // the live slots exceed kFramePayloadBudget: see there
	Corrupt,    // a pool header changed since Open or a free stack is invalid: nothing was saved
	Disabled    // the battle has no pool snapshot (BattleEffects: the pools did not open)
};

enum class RestoreResult {
	Restored,
	NotInRing,  // the frame was never saved, was not saved whole, or left the ring
	OverBudget, // the frame was over the budget: the pools were left live (the game's own re-tick)
	StageConflict, // a slot the stage's effects hold now held another effect in the saved frame: the pools were left live
	Corrupt,    // a pool header changed since Open or the saved free stack is invalid: nothing was written
	Disabled    // the battle has no pool snapshot
};

const char* Describe(SaveResult result);
const char* Describe(RestoreResult result);

// Counters for the battle's end-of-battle line.
struct EffectStateStats {
	std::uint32_t saves = 0, restores = 0, overBudget = 0, corrupt = 0, stageConflicts = 0;
	std::uint32_t stageRestores = 0; // restores that kept the stage's entries live
	std::size_t peakPayload = 0; // largest frame's live-slot bytes
};

class EffectState {
public:
	// Checks the manager (vftable, counts, each pool's layout and free stack), then reserves the whole ring.
	static std::variant<EffectState, OpenError> Open(GameMemory memory, const EffectBuild& build);

	SaveResult Save(std::uint32_t frame);
	RestoreResult Restore(std::uint32_t frame);
	// Around live-only code that may make, tick or free the stage's effects (nested calls count once): the entries it
	// allocates become the stage's, the ones it frees stop being, and the manager's seed is left as it was, so the
	// stage's effects draw no seed a Vfx effect of the same frame would have drawn.
	void BeginLiveOnly();
	void EndLiveOnly();
	// The battle starts: every live entry is the stage's (its effects were made with the stage).
	void TagLiveAsStage();
	// The stage's entries now, per pool.
	std::array<std::uint32_t, eva::kPoolCount> StageEntries() const;
	// A digest of the state saved for `frame` (its pools' counts, free regions, live list, seed and live slots), for the
	// lab's comparison of a frame's first play with its replay; empty when the frame is not saved whole.
	struct Digest {
		std::uint64_t value = 0;
		std::array<std::uint32_t, eva::kPoolCount> used{}; // live entries per pool
		std::uint32_t live = 0;                             // effects on the live list
		std::uint32_t seed = 0;
	};
	std::optional<Digest> SavedDigest(std::uint32_t frame) const;
	// A new battle: forgets every saved frame and the counts.
	void Reset();
	const EffectStateStats& Stats() const { return stats_; }

private:
	struct Pool {
		eva::PoolSpec spec;
		eva::PoolHeader header;          // as Open found it; the layout fields are never written after boot
		std::vector<std::uint8_t> isFree; // scratch, one flag per slot
		std::vector<std::uint8_t> isFreeNow; // scratch: the live pool's free flags during a restore or a scope
		std::vector<std::uint8_t> stage;  // the stage's entries now, one flag per slot
		std::vector<GameAddress> freeOrder; // scratch: a rebuilt free region
	};
	enum class Kind : std::uint8_t { Empty, Saved, OverBudget };
	struct Frame {
		std::uint32_t frame = 0;
		Kind kind = Kind::Empty;
		std::array<std::uint32_t, eva::kPoolCount> used{}, peak{};
		std::array<std::vector<GameAddress>, eva::kPoolCount> freeStacks; // all capacity entries
		eva::ListHeader liveList{};
		std::uint32_t seed = 0;
		std::array<std::vector<std::uint8_t>, eva::kPoolCount> stage; // the stage's entries at the save
		bool anyStage = false;
		std::vector<std::byte> payload; // kFramePayloadBudget, live slots in pool then slot order
	};

	EffectState(GameMemory memory, GameAddress manager, const std::array<eva::PoolHeader, eva::kPoolCount>& headers);
	bool LayoutUnchanged() const;
	SaveResult Capture(Frame& saved);
	RestoreResult Apply(Frame& saved);
	RestoreResult ApplyKeepingStage(Frame& saved);
	bool LoadFreeFlags(std::size_t pool, std::vector<std::uint8_t>& isFree) const;
	bool StageNow() const;
	Frame& SlotFor(std::uint32_t frame) { return ring_[frame % kRollbackWindowFrames]; }

	GameMemory memory_;
	GameAddress manager_;
	std::array<Pool, eva::kPoolCount> pools_;
	std::vector<Frame> ring_;
	EffectStateStats stats_;
	int liveOnlyDepth_ = 0;
	std::uint32_t liveOnlySeed_ = 0;
	std::vector<GameAddress> liveScratch_; // the rebuilt live list
};

} // namespace sfxt::game
