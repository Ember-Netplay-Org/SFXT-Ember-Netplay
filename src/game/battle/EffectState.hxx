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
// other effects need is a conflict: the restore then leaves the pools live (RestoreResult::StageConflict). The stage
// takes its slots from the bottom of the free stacks and gives them back there (BeginLiveOnly), the Vfx effects from the
// top, so a frame's Vfx effects take the same slots in its first play (the stage ran) and its replay (it did not), and a
// conflict needs a nearly full pool. Before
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
constexpr GameAddress kEcbSeed = 0x84;    // an EmEffectEcb's own EmRandom (+0x80) seed, drawn from kSeed (vf5)

// Eva::EmRandom's step (what EmEffect::vf5 draws for each new effect).
constexpr std::uint32_t NextSeed(std::uint32_t seed) { return seed * 0x19660Du + 0x3C6EF35Fu; }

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
	// stage's effects draw no seed a Vfx effect of the same frame would have drawn. Inside the scope the free regions are
	// turned over (the stage allocates from their bottom); its end turns them back, its own frees at the bottom.
	void BeginLiveOnly();
	void EndLiveOnly();
	// The battle starts: every live entry is the stage's (its effects were made with the stage), each live effect's own
	// random seed is drawn anew from `stageSeed`, and the stage's effects draw from that stream from here on: an effect
	// made before the battle carries a seed of the process's own history (menus, loading), and one the live-only stage
	// makes would otherwise draw the Vfx stream as this machine's prediction left it. Two machines' stage particles then
	// differ (two copies at delay 2, 12-04: 268 of 1,527 confirmed frames before the Vfx seed was the battle's, 42 of
	// 1,276 after).
	void BeginBattle(std::uint32_t stageSeed);
	// The stage's entries now, per pool.
	std::array<std::uint32_t, eva::kPoolCount> StageEntries() const;
	// Whether `ecb` is an effect entry the stage holds now (the orphan audit's stage owner, EvaOwners.hxx).
	bool IsStageEffect(GameAddress ecb) const;
	// A digest of the state saved for `frame` (its pools' counts, free regions, live list, seed and live slots), for the
	// lab's comparison of a frame's first play with its replay; empty when the frame is not saved whole.
	// The digest covers the Vfx effects only (the stage's entries are the stage's present, never rewound).
	struct Digest {
		// Its parts: per pool the Vfx entries' slots and their bytes, then the live list's order.
		static constexpr std::size_t kParts = 2 * eva::kPoolCount + 1, kList = kParts - 1;
		static constexpr std::size_t SlotsOf(std::size_t pool) { return 2 * pool; }
		static constexpr std::size_t BytesOf(std::size_t pool) { return 2 * pool + 1; }
		std::uint64_t value = 0;
		std::array<std::uint64_t, kParts> parts{};
		// Each Ecb word, folded over the Vfx effects (each by its slot): which words differ when "effect bytes" do.
		std::array<std::uint32_t, eva::kPoolSpecs[0].entrySize / 4> ecbWords{};
		std::array<std::uint32_t, eva::kPoolCount> used{};    // live entries per pool, the stage's included
		std::array<std::uint32_t, eva::kPoolCount> vfxUsed{}; // live entries per pool that are not the stage's
		std::uint32_t vfxLive = 0;                            // Vfx effects on the live list
		std::uint32_t seed = 0;
	};
	std::optional<Digest> SavedDigest(std::uint32_t frame) const;
	void ForgetSaves(); // keep live stage tags and battle counters
	// A new battle: forgets every saved frame and the counts.
	void Reset();
	const EffectStateStats& Stats() const { return stats_; }

private:
	struct Pool {
		eva::PoolSpec spec;
		eva::PoolHeader header;          // as Open found it; the layout fields are never written after boot
		std::vector<std::uint8_t> isFree;     // scratch: a saved frame's free flags, one per slot
		std::vector<std::uint8_t> isFreeNow;  // scratch: the live pool's free flags
		std::vector<std::uint8_t> freeBefore; // the live pool's free flags when the live-only scope opened
		bool scopeOpen = false;               // the scope turned this pool's free region over
		std::vector<std::uint8_t> stage;      // the stage's entries now, one flag per slot
		std::vector<GameAddress> freeOrder;   // scratch: a rebuilt free region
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
	std::uint32_t UsedNow(std::size_t pool) const;
	bool LoadFreeFlags(std::size_t pool, std::vector<std::uint8_t>& isFree) const;
	static void ForgetFreedStage(Pool& pool, const std::vector<std::uint8_t>& isFree); // a free entry is nobody's
	static std::uint32_t SlotOf(const Pool& pool, GameAddress entry) { return (entry - pool.header.elements) / pool.spec.entrySize; }
	static GameAddress EntryAt(const Pool& pool, std::uint32_t slot) { return pool.header.elements + slot * pool.spec.entrySize; }
	bool StageNow() const;
	Frame& SlotFor(std::uint32_t frame) { return ring_[frame % kRollbackWindowFrames]; }

	GameMemory memory_;
	GameAddress manager_;
	std::array<Pool, eva::kPoolCount> pools_;
	std::vector<Frame> ring_;
	EffectStateStats stats_;
	int liveOnlyDepth_ = 0;
	std::uint32_t liveOnlySeed_ = 0; // the Vfx stream's seed while a live-only scope draws the stage's
	std::uint32_t stageSeed_ = 0;    // the stage's stream
	std::vector<GameAddress> liveScratch_; // the rebuilt live list
	std::vector<std::uint32_t> effectIndex_; // a restore's effect slots to their payload index
};

} // namespace sfxt::game
