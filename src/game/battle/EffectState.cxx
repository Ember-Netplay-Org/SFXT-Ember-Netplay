#include "EffectState.hxx"

#include <algorithm>
#include <cstring>

namespace sfxt::game {

namespace {

using Headers = std::array<eva::PoolHeader, eva::kPoolCount>;

GameAddress UsedAt(GameAddress manager, std::size_t pool) { return eva::HeaderAt(manager, pool) + offsetof(eva::PoolHeader, used); }
GameAddress PeakAt(GameAddress manager, std::size_t pool) { return eva::HeaderAt(manager, pool) + offsetof(eva::PoolHeader, peak); }

// The header fields the game never writes after the pools are made (EmEffect::vf2).
bool SameLayout(const eva::PoolHeader& a, const eva::PoolHeader& b) {
	return a.heap == b.heap && a.elements == b.elements && a.freeStack == b.freeStack && a.capacity == b.capacity;
}

void LoadFreeStack(GameMemory memory, const eva::PoolHeader& header, std::vector<GameAddress>& out) {
	std::memcpy(out.data(), memory.At(header.freeStack), out.size() * sizeof(GameAddress));
}

// Flags the slots named by freeStack[used, capacity); false when used is past the capacity or an entry is outside the
// pool, misaligned or repeated.
bool MarkFree(const eva::PoolSpec& spec, GameAddress elements, const std::vector<GameAddress>& freeStack,
              std::uint32_t used, std::vector<std::uint8_t>& isFree) {
	std::fill(isFree.begin(), isFree.end(), std::uint8_t{0});
	if (used > spec.capacity) return false;
	for (std::uint32_t i = used; i < spec.capacity; ++i) {
		const GameAddress offset = freeStack[i] - elements;
		if (freeStack[i] < elements || offset % spec.entrySize || offset / spec.entrySize >= spec.capacity) return false;
		std::uint8_t& flag = isFree[offset / spec.entrySize];
		if (flag) return false;
		flag = 1;
	}
	return true;
}

// An EmEffectEcb's live-list link: next at +0x4, prev at +0x8 (EmEffect::vf5 links it in at the list's tail).
struct EcbLinks {
	GameAddress begin, end;
};
constexpr EcbLinks kEcbLinks{4, 12};

enum class Direction { ToPayload, ToGame };

// Copies every slot not flagged free between the pool and the payload, in slot order; returns the payload cursor.
std::byte* CopyLiveSlots(GameMemory memory, const eva::PoolSpec& spec, GameAddress elements,
                         const std::vector<std::uint8_t>& isFree, std::byte* payload, Direction direction) {
	for (std::uint32_t slot = 0; slot < spec.capacity; ++slot) {
		if (isFree[slot]) continue; // free slots keep their bytes (design 8.e)
		std::byte* game = memory.At(elements + slot * spec.entrySize);
		if (direction == Direction::ToPayload) std::memcpy(payload, game, spec.entrySize);
		else std::memcpy(game, payload, spec.entrySize);
		payload += spec.entrySize;
	}
	return payload;
}

} // namespace

const char* Describe(SaveResult result) {
	switch (result) {
	case SaveResult::Saved: return "saved";
	case SaveResult::OverBudget: return "over the budget: a restore to it leaves the pools live";
	case SaveResult::Corrupt: return "the pools are corrupt";
	case SaveResult::Disabled: return "the battle has no pool snapshot";
	}
	return "";
}

const char* Describe(RestoreResult result) {
	switch (result) {
	case RestoreResult::Restored: return "restored";
	case RestoreResult::NotInRing: return "the frame is not in the ring";
	case RestoreResult::OverBudget: return "the frame was over the budget";
	case RestoreResult::StageConflict: return "a slot the stage's effects hold now held another effect in the saved frame";
	case RestoreResult::Corrupt: return "the pools are corrupt";
	case RestoreResult::Disabled: return "the battle has no pool snapshot";
	}
	return "";
}

std::variant<EffectState, OpenError> EffectState::Open(GameMemory memory, const EffectBuild& build) {
	const GameAddress manager = build.evaManager;
	if (memory.Load<GameAddress>(manager + eva::kVftable) != build.evaManagerVftable) return OpenError::WrongVftable;
	Headers headers{};
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		const eva::PoolSpec spec = eva::kPoolSpecs[i];
		if (memory.Load<std::uint32_t>(manager + eva::kPoolCounts + 4 * static_cast<GameAddress>(i)) != spec.capacity)
			return OpenError::PoolsNotMade;
		const auto header = memory.Load<eva::PoolHeader>(eva::HeaderAt(manager, i));
		if (header.capacity != spec.capacity || header.freeStack != header.elements + header.capacity * spec.entrySize)
			return OpenError::PoolLayout;
		std::vector<GameAddress> freeStack(spec.capacity);
		std::vector<std::uint8_t> isFree(spec.capacity);
		LoadFreeStack(memory, header, freeStack);
		if (!MarkFree(spec, header.elements, freeStack, header.used, isFree)) return OpenError::FreeStackCorrupt;
		headers[i] = header;
	}
	return EffectState(memory, manager, headers);
}

EffectState::EffectState(GameMemory memory, GameAddress manager, const Headers& headers)
    : memory_(memory), manager_(manager), ring_(kRollbackWindowFrames) {
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		const eva::PoolSpec spec = eva::kPoolSpecs[i];
		pools_[i] = {spec,
		             headers[i],
		             std::vector<std::uint8_t>(spec.capacity),
		             std::vector<std::uint8_t>(spec.capacity),
		             std::vector<std::uint8_t>(spec.capacity),
		             false,
		             std::vector<std::uint8_t>(spec.capacity),
		             {}};
		pools_[i].freeOrder.reserve(spec.capacity);
		for (Frame& frame : ring_) {
			frame.freeStacks[i].resize(spec.capacity);
			frame.stage[i].resize(spec.capacity);
		}
	}
	for (Frame& frame : ring_) frame.payload.resize(kFramePayloadBudget);
	liveScratch_.reserve(eva::kPoolSpecs[0].capacity);
	effectIndex_.resize(eva::kPoolSpecs[0].capacity);
}

bool EffectState::LayoutUnchanged() const {
	for (std::size_t i = 0; i < eva::kPoolCount; ++i)
		if (!SameLayout(memory_.Load<eva::PoolHeader>(eva::HeaderAt(manager_, i)), pools_[i].header)) return false;
	return true;
}

SaveResult EffectState::Save(std::uint32_t frame) {
	Frame& saved = SlotFor(frame);
	saved.frame = frame;
	saved.kind = Kind::Empty;
	const SaveResult result = Capture(saved);
	switch (result) {
	case SaveResult::Saved: ++stats_.saves; break;
	case SaveResult::OverBudget: ++stats_.saves, ++stats_.overBudget; break;
	case SaveResult::Corrupt: ++stats_.corrupt; break;
	case SaveResult::Disabled: break;
	}
	return result;
}

// Validates all three pools, then decides the budget, then copies: a frame is saved whole or not at all.
SaveResult EffectState::Capture(Frame& saved) {
	if (!LayoutUnchanged()) return SaveResult::Corrupt;
	std::size_t payload = 0;
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		Pool& pool = pools_[i];
		saved.used[i] = memory_.Load<std::uint32_t>(UsedAt(manager_, i));
		saved.peak[i] = memory_.Load<std::uint32_t>(PeakAt(manager_, i));
		LoadFreeStack(memory_, pool.header, saved.freeStacks[i]);
		if (!MarkFree(pool.spec, pool.header.elements, saved.freeStacks[i], saved.used[i], pool.isFree)) return SaveResult::Corrupt;
		payload += std::size_t{saved.used[i]} * pool.spec.entrySize;
	}
	stats_.peakPayload = (std::max)(stats_.peakPayload, payload);
	if (payload > kFramePayloadBudget) {
		saved.kind = Kind::OverBudget;
		return SaveResult::OverBudget;
	}
	saved.liveList = memory_.Load<eva::ListHeader>(manager_ + eva::kLiveList);
	saved.seed = memory_.Load<std::uint32_t>(manager_ + eva::kSeed);
	std::byte* cursor = saved.payload.data();
	saved.anyStage = false;
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		Pool& pool = pools_[i];
		ForgetFreedStage(pool, pool.isFree);
		saved.stage[i] = pool.stage;
		saved.anyStage |= std::find(pool.stage.begin(), pool.stage.end(), std::uint8_t{1}) != pool.stage.end();
		cursor = CopyLiveSlots(memory_, pool.spec, pool.header.elements, pool.isFree, cursor, Direction::ToPayload);
	}
	saved.kind = Kind::Saved;
	return SaveResult::Saved;
}

// The Vfx effects' part of the frame saved for `frame`, in a form a replay reproduces: the stage's entries (live, never
// rewound: their bytes and slots are the stage's present, not the frame's) are left out, and so are the live-list links,
// whose neighbours may be the stage's; the list's order is hashed as the Vfx effects' slots in list order instead.
std::optional<EffectState::Digest> EffectState::SavedDigest(std::uint32_t frame) const {
	const Frame& saved = ring_[frame % kRollbackWindowFrames];
	if (saved.kind != Kind::Saved || saved.frame != frame) return std::nullopt;
	struct Fnv {
		std::uint64_t h = 0xCBF29CE484222325ull;
		void Mix(const void* data, std::size_t size) {
			for (const auto* b = static_cast<const std::uint8_t*>(data); size--; ++b) h = (h ^ *b) * 0x100000001B3ull;
		}
	};
	std::array<Fnv, Digest::kParts> parts;
	Digest digest{0, {}, {}, saved.used, {}, 0, saved.seed};
	std::array<std::uint8_t, eva::kPoolSpecs[2].capacity> isFree{};
	std::array<const std::byte*, eva::kPoolSpecs[0].capacity> effectBytes{};
	const std::byte* cursor = saved.payload.data();
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		const eva::PoolSpec spec = pools_[i].spec;
		const std::vector<GameAddress>& region = saved.freeStacks[i];
		Fnv& slots = parts[Digest::SlotsOf(i)];
		Fnv& bytes = parts[Digest::BytesOf(i)];
		std::fill(isFree.begin(), isFree.end(), std::uint8_t{0});
		for (std::uint32_t k = saved.used[i]; k < spec.capacity; ++k)
			isFree[(region[k] - pools_[i].header.elements) / spec.entrySize] = 1; // checked by Capture's MarkFree
		for (std::uint32_t slot = 0; slot < spec.capacity; ++slot) {
			if (isFree[slot]) continue;
			const std::byte* entry = cursor;
			cursor += spec.entrySize;
			if (i == 0) effectBytes[slot] = entry;
			if (saved.stage[i][slot]) continue;
			++digest.vfxUsed[i];
			slots.Mix(&slot, sizeof slot);
			if (i != 0) {
				bytes.Mix(entry, spec.entrySize);
				continue;
			}
			bytes.Mix(entry, kEcbLinks.begin);
			bytes.Mix(entry + kEcbLinks.end, spec.entrySize - kEcbLinks.end);
			for (std::size_t w = 0; w < digest.ecbWords.size(); ++w) {
				if (4 * w >= kEcbLinks.begin && 4 * w < kEcbLinks.end) continue;
				std::uint32_t word;
				std::memcpy(&word, entry + 4 * w, sizeof word);
				digest.ecbWords[w] = (digest.ecbWords[w] ^ word) * 0x9E3779B1u + slot;
			}
		}
	}
	const GameAddress sentinel = manager_ + eva::kLiveList;
	const Pool& effects = pools_[0];
	GameAddress link = saved.liveList.next;
	for (std::uint32_t walked = 0; link != sentinel && walked <= effects.spec.capacity; ++walked) {
		const std::uint32_t slot = (link - kEcbLinks.begin - effects.header.elements) / effects.spec.entrySize;
		if (slot >= effects.spec.capacity || !effectBytes[slot]) break; // not a live entry: Apply refuses such a list
		if (!saved.stage[0][slot]) {
			++digest.vfxLive;
			parts[Digest::kList].Mix(&slot, sizeof slot);
		}
		std::memcpy(&link, effectBytes[slot] + kEcbLinks.begin, sizeof link);
	}
	Fnv all;
	for (std::size_t p = 0; p < Digest::kParts; ++p) {
		digest.parts[p] = parts[p].h;
		all.Mix(&parts[p].h, sizeof parts[p].h);
	}
	all.Mix(&saved.seed, sizeof saved.seed);
	digest.value = all.h;
	return digest;
}

RestoreResult EffectState::Restore(std::uint32_t frame) {
	Frame& saved = SlotFor(frame);
	if (saved.frame != frame || saved.kind == Kind::Empty) return RestoreResult::NotInRing;
	if (saved.kind == Kind::OverBudget) return RestoreResult::OverBudget;
	const bool stage = saved.anyStage || StageNow();
	const RestoreResult result = Apply(saved);
	switch (result) {
	case RestoreResult::Restored: ++stats_.restores, stats_.stageRestores += stage ? 1 : 0; break;
	case RestoreResult::Corrupt: ++stats_.corrupt; break;
	case RestoreResult::StageConflict: ++stats_.stageConflicts; break;
	default: break;
	}
	return result;
}

void EffectState::ForgetSaves() {
	for (Frame& frame : ring_) frame.kind = Kind::Empty;
}

void EffectState::Reset() {
	ForgetSaves();
	for (Pool& pool : pools_) std::fill(pool.stage.begin(), pool.stage.end(), std::uint8_t{0});
	liveOnlyDepth_ = 0;
	stats_ = {};
}

std::uint32_t EffectState::UsedNow(std::size_t i) const {
	return memory_.Load<std::uint32_t>(UsedAt(manager_, i));
}

// The live pool's free flags (its free stack's region), false when the stack is not one.
bool EffectState::LoadFreeFlags(std::size_t i, std::vector<std::uint8_t>& isFree) const {
	const Pool& pool = pools_[i];
	const std::uint32_t used = UsedNow(i);
	std::fill(isFree.begin(), isFree.end(), std::uint8_t{0});
	if (used > pool.spec.capacity) return false;
	for (std::uint32_t k = used; k < pool.spec.capacity; ++k) {
		const GameAddress entry = memory_.Load<GameAddress>(pool.header.freeStack + 4 * k);
		const GameAddress offset = entry - pool.header.elements;
		if (entry < pool.header.elements || offset % pool.spec.entrySize || offset / pool.spec.entrySize >= pool.spec.capacity) return false;
		isFree[offset / pool.spec.entrySize] = 1;
	}
	return true;
}

void EffectState::ForgetFreedStage(Pool& pool, const std::vector<std::uint8_t>& isFree) {
	for (std::uint32_t slot = 0; slot < pool.spec.capacity; ++slot)
		if (isFree[slot]) pool.stage[slot] = 0;
}

bool EffectState::StageNow() const {
	for (const Pool& pool : pools_)
		if (std::find(pool.stage.begin(), pool.stage.end(), std::uint8_t{1}) != pool.stage.end()) return true;
	return false;
}

// The free region's order decides which slots the next allocations take. The Vfx effects take theirs from the top (the
// game's order); inside a live-only scope the region is turned over, so the stage takes the entries that have been free
// longest, from the bottom, and the scope's own frees go to the bottom when it ends. So the Vfx effects of a frame take
// the same slots whether the stage ran in that frame (a first play) or not (a replay, where the restore leaves out the
// stage's entries and puts the ones it freed since at the bottom): a frame's first play and its replay save the same
// Vfx pools, and the stage meets a slot a saved frame's Vfx effect needs only when the pool is nearly full.
void EffectState::BeginLiveOnly() {
	if (liveOnlyDepth_++ > 0) return;
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		Pool& pool = pools_[i];
		pool.scopeOpen = LoadFreeFlags(i, pool.freeBefore);
		if (!pool.scopeOpen) continue;
		const std::uint32_t used = UsedNow(i);
		auto* region = reinterpret_cast<GameAddress*>(memory_.At(pool.header.freeStack + 4 * used));
		std::reverse(region, region + (pool.spec.capacity - used));
	}
	liveOnlySeed_ = memory_.Load<std::uint32_t>(manager_ + eva::kSeed);
	memory_.Store(manager_ + eva::kSeed, stageSeed_);
}

void EffectState::EndLiveOnly() {
	if (liveOnlyDepth_ == 0 || --liveOnlyDepth_ > 0) return;
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		Pool& pool = pools_[i];
		if (!pool.scopeOpen || !LoadFreeFlags(i, pool.isFreeNow)) continue;
		for (std::uint32_t slot = 0; slot < pool.spec.capacity; ++slot)
			if (pool.freeBefore[slot] && !pool.isFreeNow[slot]) pool.stage[slot] = 1; // the stage allocated it
		ForgetFreedStage(pool, pool.isFreeNow);
		// The region turned back: the entries free before the scope in their order, then the scope's frees, by slot.
		const std::uint32_t used = UsedNow(i);
		auto* region = reinterpret_cast<GameAddress*>(memory_.At(pool.header.freeStack + 4 * used));
		const std::uint32_t free = pool.spec.capacity - used;
		pool.freeOrder.clear();
		for (std::uint32_t k = free; k-- > 0;)
			if (pool.freeBefore[SlotOf(pool, region[k])]) pool.freeOrder.push_back(region[k]);
		for (std::uint32_t slot = 0; slot < pool.spec.capacity; ++slot)
			if (pool.isFreeNow[slot] && !pool.freeBefore[slot]) pool.freeOrder.push_back(EntryAt(pool, slot));
		std::copy(pool.freeOrder.begin(), pool.freeOrder.end(), region);
	}
	stageSeed_ = memory_.Load<std::uint32_t>(manager_ + eva::kSeed);
	memory_.Store(manager_ + eva::kSeed, liveOnlySeed_);
}

void EffectState::BeginBattle(std::uint32_t stageSeed) {
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		Pool& pool = pools_[i];
		if (!LoadFreeFlags(i, pool.isFreeNow)) continue;
		for (std::uint32_t slot = 0; slot < pool.spec.capacity; ++slot) pool.stage[slot] = pool.isFreeNow[slot] ? 0 : 1;
	}
	const Pool& effects = pools_[0];
	for (std::uint32_t slot = 0; slot < effects.spec.capacity; ++slot) {
		if (!effects.stage[slot]) continue;
		stageSeed = eva::NextSeed(stageSeed);
		memory_.Store(EntryAt(effects, slot) + eva::kEcbSeed, stageSeed);
	}
	stageSeed_ = stageSeed;
}

std::array<std::uint32_t, eva::kPoolCount> EffectState::StageEntries() const {
	std::array<std::uint32_t, eva::kPoolCount> counts{};
	for (std::size_t i = 0; i < eva::kPoolCount; ++i)
		counts[i] = static_cast<std::uint32_t>(std::count(pools_[i].stage.begin(), pools_[i].stage.end(), std::uint8_t{1}));
	return counts;
}

bool EffectState::IsStageEffect(GameAddress ecb) const {
	const Pool& effects = pools_[0];
	if (ecb < effects.header.elements || (ecb - effects.header.elements) % effects.spec.entrySize) return false;
	const std::uint32_t slot = SlotOf(effects, ecb);
	return slot < effects.spec.capacity && effects.stage[slot];
}

// The saved frame written back, except the stage's entries, which are kept as they are now (with no stage entry, then or
// now, that is the saved frame exactly). Everything is checked before anything is written.
RestoreResult EffectState::Apply(Frame& saved) {
	if (!LayoutUnchanged()) return RestoreResult::Corrupt;
	// 1. The saved and the live free flags, the stage's live entries now, and the conflicts.
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		Pool& pool = pools_[i];
		if (!MarkFree(pool.spec, pool.header.elements, saved.freeStacks[i], saved.used[i], pool.isFree)) return RestoreResult::Corrupt;
		if (!LoadFreeFlags(i, pool.isFreeNow)) return RestoreResult::Corrupt;
		ForgetFreedStage(pool, pool.isFreeNow);
		for (std::uint32_t slot = 0; slot < pool.spec.capacity; ++slot)
			if (pool.stage[slot] && !pool.isFree[slot] && !saved.stage[i][slot]) return RestoreResult::StageConflict;
	}
	// 2. The live list: the saved frame's effects that were not the stage's, in the saved order (walked through the
	// payload, which holds the live slots in slot order), then the stage's effects now, in the live order.
	Pool& effects = pools_[0];
	const GameAddress sentinel = manager_ + eva::kLiveList;
	const auto validEcb = [&](GameAddress ecb) {
		return ecb >= effects.header.elements && (ecb - effects.header.elements) % effects.spec.entrySize == 0 &&
		       SlotOf(effects, ecb) < effects.spec.capacity;
	};
	std::uint32_t index = 0;
	for (std::uint32_t slot = 0; slot < effects.spec.capacity; ++slot) effectIndex_[slot] = effects.isFree[slot] ? 0 : index++;
	liveScratch_.clear();
	GameAddress link = saved.liveList.next;
	for (std::uint32_t walked = 0; link != sentinel; ++walked) {
		const GameAddress ecb = link - kEcbLinks.begin;
		if (walked > effects.spec.capacity || !validEcb(ecb) || effects.isFree[SlotOf(effects, ecb)]) return RestoreResult::Corrupt;
		if (!saved.stage[0][SlotOf(effects, ecb)]) liveScratch_.push_back(ecb);
		std::memcpy(&link, saved.payload.data() + effectIndex_[SlotOf(effects, ecb)] * effects.spec.entrySize + kEcbLinks.begin, sizeof link);
	}
	link = memory_.Load<GameAddress>(sentinel);
	for (std::uint32_t walked = 0; link != sentinel; ++walked) {
		const GameAddress ecb = link - kEcbLinks.begin;
		if (walked > effects.spec.capacity || !validEcb(ecb)) return RestoreResult::Corrupt;
		if (effects.stage[SlotOf(effects, ecb)]) liveScratch_.push_back(ecb);
		link = memory_.Load<GameAddress>(link);
	}
	// 3. Each pool's free region: the saved region's order without the stage's entries now, then the entries the stage
	// held at the save and holds no more, by slot (where EndLiveOnly puts the stage's frees).
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		Pool& pool = pools_[i];
		pool.freeOrder.clear();
		for (std::uint32_t k = saved.used[i]; k < pool.spec.capacity; ++k) {
			const GameAddress entry = saved.freeStacks[i][k];
			if (!pool.stage[SlotOf(pool, entry)]) pool.freeOrder.push_back(entry);
		}
		for (std::uint32_t slot = 0; slot < pool.spec.capacity; ++slot)
			if (!pool.isFree[slot] && saved.stage[i][slot] && !pool.stage[slot]) pool.freeOrder.push_back(EntryAt(pool, slot));
	}
	// 4. Write: the saved entries that were not the stage's, the free stacks and counts, the live list, the seed.
	std::byte* cursor = saved.payload.data();
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		Pool& pool = pools_[i];
		for (std::uint32_t slot = 0; slot < pool.spec.capacity; ++slot) {
			if (pool.isFree[slot]) continue;
			if (!saved.stage[i][slot]) std::memcpy(memory_.At(EntryAt(pool, slot)), cursor, pool.spec.entrySize);
			cursor += pool.spec.entrySize;
		}
		// The whole saved stack (below the region it is history no allocation reads), then the region as rebuilt.
		const auto used = static_cast<std::uint32_t>(pool.spec.capacity - pool.freeOrder.size());
		std::memcpy(memory_.At(pool.header.freeStack), saved.freeStacks[i].data(), saved.freeStacks[i].size() * sizeof(GameAddress));
		std::memcpy(memory_.At(pool.header.freeStack + 4 * used), pool.freeOrder.data(), pool.freeOrder.size() * sizeof(GameAddress));
		memory_.Store(UsedAt(manager_, i), used);
		memory_.Store(PeakAt(manager_, i), (std::max)(saved.peak[i], used));
	}
	const std::size_t n = liveScratch_.size();
	for (std::size_t k = 0; k < n; ++k) {
		const GameAddress here = liveScratch_[k] + kEcbLinks.begin;
		memory_.Store(here, k + 1 < n ? liveScratch_[k + 1] + kEcbLinks.begin : sentinel);
		memory_.Store(here + 4, k > 0 ? liveScratch_[k - 1] + kEcbLinks.begin : sentinel);
	}
	memory_.Store(sentinel, eva::ListHeader{n ? liveScratch_.front() + kEcbLinks.begin : sentinel,
	                                        n ? liveScratch_.back() + kEcbLinks.begin : sentinel, static_cast<std::uint32_t>(n)});
	memory_.Store(manager_ + eva::kSeed, saved.seed);
	return RestoreResult::Restored;
}

} // namespace sfxt::game
