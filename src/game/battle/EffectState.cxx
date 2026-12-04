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
		pools_[i] = {spec, headers[i], std::vector<std::uint8_t>(spec.capacity), std::vector<std::uint8_t>(spec.capacity),
		             std::vector<std::uint8_t>(spec.capacity), std::vector<GameAddress>(spec.capacity)};
		for (Frame& frame : ring_) {
			frame.freeStacks[i].resize(spec.capacity);
			frame.stage[i].resize(spec.capacity);
		}
	}
	for (Frame& frame : ring_) frame.payload.resize(kFramePayloadBudget);
	liveScratch_.reserve(eva::kPoolSpecs[0].capacity);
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
		for (std::uint32_t slot = 0; slot < pool.spec.capacity; ++slot) {
			if (pool.isFree[slot]) pool.stage[slot] = 0; // a freed entry stops being the stage's
			saved.anyStage |= pool.stage[slot] != 0;
		}
		saved.stage[i] = pool.stage;
		cursor = CopyLiveSlots(memory_, pool.spec, pool.header.elements, pool.isFree, cursor, Direction::ToPayload);
	}
	saved.kind = Kind::Saved;
	return SaveResult::Saved;
}

std::optional<EffectState::Digest> EffectState::SavedDigest(std::uint32_t frame) const {
	const Frame& saved = ring_[frame % kRollbackWindowFrames];
	if (saved.kind != Kind::Saved || saved.frame != frame) return std::nullopt;
	std::uint64_t h = 0xCBF29CE484222325ull;
	const auto mix = [&h](const void* data, std::size_t size) {
		for (const auto* b = static_cast<const std::uint8_t*>(data); size--; ++b) h = (h ^ *b) * 0x100000001B3ull;
	};
	std::size_t payload = 0;
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		mix(&saved.used[i], sizeof saved.used[i]);
		const std::vector<GameAddress>& free = saved.freeStacks[i];
		mix(free.data() + saved.used[i], (free.size() - saved.used[i]) * sizeof(GameAddress));
		payload += std::size_t{saved.used[i]} * pools_[i].spec.entrySize;
	}
	mix(&saved.liveList, sizeof saved.liveList);
	mix(&saved.seed, sizeof saved.seed);
	mix(saved.payload.data(), payload);
	return Digest{h, saved.used, saved.liveList.count, saved.seed};
}

RestoreResult EffectState::Restore(std::uint32_t frame) {
	Frame& saved = SlotFor(frame);
	if (saved.frame != frame || saved.kind == Kind::Empty) return RestoreResult::NotInRing;
	if (saved.kind == Kind::OverBudget) return RestoreResult::OverBudget;
	const RestoreResult result = Apply(saved);
	if (result == RestoreResult::Restored) ++stats_.restores;
	if (result == RestoreResult::Corrupt) ++stats_.corrupt;
	if (result == RestoreResult::StageConflict) ++stats_.stageConflicts;
	return result;
}

// Checks before it writes: every pool's mask is rebuilt from the saved free stack first.
RestoreResult EffectState::Apply(Frame& saved) {
	if (!LayoutUnchanged()) return RestoreResult::Corrupt;
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		Pool& pool = pools_[i];
		if (!MarkFree(pool.spec, pool.header.elements, saved.freeStacks[i], saved.used[i], pool.isFree)) return RestoreResult::Corrupt;
	}
	if (saved.anyStage || StageNow()) return ApplyKeepingStage(saved);
	std::byte* cursor = saved.payload.data();
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		const Pool& pool = pools_[i];
		cursor = CopyLiveSlots(memory_, pool.spec, pool.header.elements, pool.isFree, cursor, Direction::ToGame);
		std::memcpy(memory_.At(pool.header.freeStack), saved.freeStacks[i].data(), saved.freeStacks[i].size() * sizeof(GameAddress));
		memory_.Store(UsedAt(manager_, i), saved.used[i]);
		memory_.Store(PeakAt(manager_, i), saved.peak[i]);
	}
	memory_.Store(manager_ + eva::kLiveList, saved.liveList);
	memory_.Store(manager_ + eva::kSeed, saved.seed);
	return RestoreResult::Restored;
}

void EffectState::Reset() {
	for (Frame& frame : ring_) frame.kind = Kind::Empty;
	for (Pool& pool : pools_) std::fill(pool.stage.begin(), pool.stage.end(), std::uint8_t{0});
	liveOnlyDepth_ = 0;
	stats_ = {};
}

// The live pool's free flags (its free stack's region), false when the stack is not one.
bool EffectState::LoadFreeFlags(std::size_t i, std::vector<std::uint8_t>& isFree) const {
	const Pool& pool = pools_[i];
	const auto used = memory_.Load<std::uint32_t>(UsedAt(manager_, i));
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

bool EffectState::StageNow() const {
	for (const Pool& pool : pools_)
		if (std::find(pool.stage.begin(), pool.stage.end(), std::uint8_t{1}) != pool.stage.end()) return true;
	return false;
}

void EffectState::BeginLiveOnly() {
	if (liveOnlyDepth_++ > 0) return;
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) LoadFreeFlags(i, pools_[i].isFree);
	liveOnlySeed_ = memory_.Load<std::uint32_t>(manager_ + eva::kSeed);
}

void EffectState::EndLiveOnly() {
	if (liveOnlyDepth_ == 0 || --liveOnlyDepth_ > 0) return;
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		Pool& pool = pools_[i];
		if (!LoadFreeFlags(i, pool.isFreeNow)) continue;
		for (std::uint32_t slot = 0; slot < pool.spec.capacity; ++slot) {
			if (pool.isFree[slot] && !pool.isFreeNow[slot]) pool.stage[slot] = 1; // the stage allocated it
			if (pool.isFreeNow[slot]) pool.stage[slot] = 0;
		}
	}
	memory_.Store(manager_ + eva::kSeed, liveOnlySeed_);
}

void EffectState::TagLiveAsStage() {
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		Pool& pool = pools_[i];
		if (!LoadFreeFlags(i, pool.isFreeNow)) continue;
		for (std::uint32_t slot = 0; slot < pool.spec.capacity; ++slot) pool.stage[slot] = pool.isFreeNow[slot] ? 0 : 1;
	}
}

std::array<std::uint32_t, eva::kPoolCount> EffectState::StageEntries() const {
	std::array<std::uint32_t, eva::kPoolCount> counts{};
	for (std::size_t i = 0; i < eva::kPoolCount; ++i)
		counts[i] = static_cast<std::uint32_t>(std::count(pools_[i].stage.begin(), pools_[i].stage.end(), std::uint8_t{1}));
	return counts;
}

// The saved frame's entries that were not the stage's written back, the stage's entries now kept. pool.isFree holds the
// saved free flags (Apply's MarkFree). Everything is checked before anything is written.
RestoreResult EffectState::ApplyKeepingStage(Frame& saved) {
	// 1. The live pools' free flags, the stage's live entries now, and the conflicts.
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		Pool& pool = pools_[i];
		if (!LoadFreeFlags(i, pool.isFreeNow)) return RestoreResult::Corrupt;
		for (std::uint32_t slot = 0; slot < pool.spec.capacity; ++slot) {
			if (pool.isFreeNow[slot]) pool.stage[slot] = 0;
			if (pool.stage[slot] && !pool.isFree[slot] && !saved.stage[i][slot]) return RestoreResult::StageConflict;
		}
	}
	// 2. The live list: the saved frame's effects that were not the stage's, in the saved order (walked through the
	// payload, which holds the live slots in slot order), then the stage's effects now, in the live order.
	const Pool& effects = pools_[0];
	const GameAddress sentinel = manager_ + eva::kLiveList;
	const auto slotOf = [&](GameAddress ecb) { return (ecb - effects.header.elements) / effects.spec.entrySize; };
	const auto validEcb = [&](GameAddress ecb) {
		return ecb >= effects.header.elements && (ecb - effects.header.elements) % effects.spec.entrySize == 0 &&
		       slotOf(ecb) < effects.spec.capacity;
	};
	const auto savedEntry = [&](std::uint32_t wanted) {
		std::size_t index = 0;
		for (std::uint32_t slot = 0; slot < wanted; ++slot) index += effects.isFree[slot] ? 0 : 1;
		return saved.payload.data() + index * effects.spec.entrySize;
	};
	liveScratch_.clear();
	GameAddress link = saved.liveList.next;
	for (std::uint32_t walked = 0; link != sentinel; ++walked) {
		const GameAddress ecb = link - 4;
		if (walked > effects.spec.capacity || !validEcb(ecb) || effects.isFree[slotOf(ecb)]) return RestoreResult::Corrupt;
		if (!saved.stage[0][slotOf(ecb)]) liveScratch_.push_back(ecb);
		std::memcpy(&link, savedEntry(slotOf(ecb)) + 4, sizeof link);
	}
	link = memory_.Load<GameAddress>(sentinel);
	for (std::uint32_t walked = 0; link != sentinel; ++walked) {
		const GameAddress ecb = link - 4;
		if (walked > effects.spec.capacity || !validEcb(ecb)) return RestoreResult::Corrupt;
		if (effects.stage[slotOf(ecb)]) liveScratch_.push_back(ecb);
		link = memory_.Load<GameAddress>(link);
	}
	// 3. Each pool's free region: the saved region's order without the stage's entries now, then the entries the stage
	// held at the save and holds no more.
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		Pool& pool = pools_[i];
		pool.freeOrder.clear();
		for (std::uint32_t k = saved.used[i]; k < pool.spec.capacity; ++k) {
			const GameAddress entry = saved.freeStacks[i][k];
			if (!pool.stage[(entry - pool.header.elements) / pool.spec.entrySize]) pool.freeOrder.push_back(entry);
		}
		for (std::uint32_t slot = 0; slot < pool.spec.capacity; ++slot)
			if (!pool.isFree[slot] && saved.stage[i][slot] && !pool.stage[slot])
				pool.freeOrder.push_back(pool.header.elements + slot * pool.spec.entrySize);
	}
	// 4. Write: the saved entries that were not the stage's, the free stacks and counts, the live list, the seed.
	std::byte* cursor = saved.payload.data();
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		Pool& pool = pools_[i];
		for (std::uint32_t slot = 0; slot < pool.spec.capacity; ++slot) {
			if (pool.isFree[slot]) continue;
			if (!saved.stage[i][slot]) std::memcpy(memory_.At(pool.header.elements + slot * pool.spec.entrySize), cursor, pool.spec.entrySize);
			cursor += pool.spec.entrySize;
		}
		const auto used = static_cast<std::uint32_t>(pool.spec.capacity - pool.freeOrder.size());
		std::memcpy(memory_.At(pool.header.freeStack + 4 * used), pool.freeOrder.data(), pool.freeOrder.size() * sizeof(GameAddress));
		memory_.Store(UsedAt(manager_, i), used);
		memory_.Store(PeakAt(manager_, i), (std::max)(saved.peak[i], used));
	}
	const std::size_t n = liveScratch_.size();
	for (std::size_t k = 0; k < n; ++k) {
		const GameAddress here = liveScratch_[k] + 4;
		memory_.Store(here, k + 1 < n ? liveScratch_[k + 1] + 4 : sentinel);
		memory_.Store(here + 4, k > 0 ? liveScratch_[k - 1] + 4 : sentinel);
	}
	memory_.Store(sentinel, eva::ListHeader{n ? liveScratch_.front() + 4 : sentinel, n ? liveScratch_.back() + 4 : sentinel,
	                                        static_cast<std::uint32_t>(n)});
	memory_.Store(manager_ + eva::kSeed, saved.seed);
	++stats_.stageRestores;
	return RestoreResult::Restored;
}

} // namespace sfxt::game
