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
		pools_[i] = {spec, headers[i], std::vector<std::uint8_t>(spec.capacity)};
		for (Frame& frame : ring_) frame.freeStacks[i].resize(spec.capacity);
	}
	for (Frame& frame : ring_) frame.payload.resize(kFramePayloadBudget);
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
	for (const Pool& pool : pools_)
		cursor = CopyLiveSlots(memory_, pool.spec, pool.header.elements, pool.isFree, cursor, Direction::ToPayload);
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
	return result;
}

// Checks before it writes: every pool's mask is rebuilt from the saved free stack first.
RestoreResult EffectState::Apply(Frame& saved) {
	if (!LayoutUnchanged()) return RestoreResult::Corrupt;
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		Pool& pool = pools_[i];
		if (!MarkFree(pool.spec, pool.header.elements, saved.freeStacks[i], saved.used[i], pool.isFree)) return RestoreResult::Corrupt;
	}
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

void EffectState::ForgetSavedFrames() {
	for (Frame& frame : ring_) frame.kind = Kind::Empty;
}

void EffectState::Reset() {
	ForgetSavedFrames();
	stats_ = {};
}

} // namespace sfxt::game
