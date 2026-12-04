#include "TraceState.hxx"

#include <cstring>

namespace sfxt::game {

using namespace trace_engine;

std::variant<TraceState, OpenError> TraceState::Open(GameMemory memory, GameAddress engine, GameAddress vftable) {
	if (memory.Load<GameAddress>(engine + kVftable) != vftable) return OpenError::WrongVftable;
	std::array<Pool, kPoolCount> pools{};
	for (std::size_t i = 0; i < kPoolCount; ++i) {
		Pool& p = pools[i];
		p.header = PoolAt(engine, i);
		p.block = memory.Load<GameAddress>(p.header + kBlock);
		p.entries = memory.Load<GameAddress>(p.header + kEntries);
		p.records = memory.Load<GameAddress>(p.header + kRecords);
		p.capacity = memory.Load<std::uint32_t>(p.header + kCapacity);
		p.entrySize = kEntrySizes[i];
		if (!p.block) return OpenError::PoolsNotMade;
		if (p.entries != p.block || p.capacity == 0 || p.capacity > 0x10000 || p.records != p.entries + p.capacity * p.entrySize)
			return OpenError::PoolLayout;
	}
	return TraceState(memory, engine, pools);
}

TraceState::TraceState(GameMemory memory, GameAddress engine, const std::array<Pool, kPoolCount>& pools)
    : memory_(memory), engine_(engine), pools_(pools), ring_(kRollbackWindowFrames) {
	std::size_t runsAtMost = 0, entryBytes = 0;
	for (const Pool& p : pools_) {
		runsAtMost += p.capacity;
		entryBytes += p.capacity * p.entrySize;
	}
	for (Frame& f : ring_) {
		f.state.resize(kStateEnd - kState);
		for (std::size_t i = 0; i < kPoolCount; ++i) f.records[i].resize(pools_[i].capacity * kRecordSize);
		f.runs.reserve(runsAtMost);
		f.payload.resize(entryBytes); // every entry live: a frame always fits
	}
}

void TraceState::Reset() {
	for (Frame& f : ring_) f.kind = Kind::Empty;
	stats_ = {};
}

// The fields the game writes only when it makes the pools (the engine's init).
bool TraceState::LayoutUnchanged() const {
	for (const Pool& p : pools_) {
		if (memory_.Load<GameAddress>(p.header + kBlock) != p.block || memory_.Load<GameAddress>(p.header + kEntries) != p.entries ||
		    memory_.Load<GameAddress>(p.header + kRecords) != p.records || memory_.Load<std::uint32_t>(p.header + kCapacity) != p.capacity)
			return false;
	}
	return true;
}

// Every pool's live-run list, walked from its head sentinel to its end sentinel: each record one of the pool's own, each
// run inside the pool; no more runs than entries (a cycle is not a list). False when a list does not walk so.
bool TraceState::CollectLiveRuns(Frame& saved) const {
	saved.runs.clear();
	for (std::size_t i = 0; i < kPoolCount; ++i) {
		const Pool& p = pools_[i];
		const GameAddress end = p.header + kLiveEnd;
		std::uint32_t walked = 0;
		for (GameAddress record = memory_.Load<GameAddress>(p.header + kLiveFirst); record != end;
		     record = memory_.Load<GameAddress>(record + kRunNext)) {
			if (record < p.records || (record - p.records) % kRecordSize || (record - p.records) / kRecordSize >= p.capacity ||
			    ++walked > p.capacity)
				return false;
			const GameAddress first = memory_.Load<GameAddress>(record + kRunFirst);
			const std::uint32_t count = memory_.Load<std::uint32_t>(record + kRunCount);
			if (first < p.entries || (first - p.entries) % p.entrySize || count == 0 ||
			    (first - p.entries) / p.entrySize + count > p.capacity)
				return false;
			saved.runs.push_back({i, first, count * p.entrySize});
		}
	}
	return true;
}

SaveResult TraceState::Save(std::uint32_t frame) {
	Frame& saved = SlotFor(frame);
	saved.kind = Kind::Empty;
	saved.frame = frame;
	if (!LayoutUnchanged() || !CollectLiveRuns(saved)) {
		++stats_.corrupt;
		return SaveResult::Corrupt;
	}
	std::size_t bytes = 0;
	for (const Run& run : saved.runs) bytes += run.bytes;
	++stats_.saves;
	std::memcpy(saved.state.data(), memory_.At(engine_ + kState), saved.state.size());
	for (std::size_t i = 0; i < kPoolCount; ++i) std::memcpy(saved.records[i].data(), memory_.At(pools_[i].records), saved.records[i].size());
	std::byte* cursor = saved.payload.data();
	for (const Run& run : saved.runs) {
		std::memcpy(cursor, memory_.At(run.first), run.bytes);
		cursor += run.bytes;
	}
	saved.kind = Kind::Saved;
	if (saved.runs.size() > stats_.peakLive) stats_.peakLive = static_cast<std::uint32_t>(saved.runs.size());
	if (bytes > stats_.peakPayload) stats_.peakPayload = bytes;
	return SaveResult::Saved;
}

RestoreResult TraceState::Restore(std::uint32_t frame) {
	const RestoreResult result = Apply(SlotFor(frame), frame);
	if (result == RestoreResult::Restored) ++stats_.restores;
	else ++stats_.missed;
	return result;
}

RestoreResult TraceState::Apply(const Frame& saved, std::uint32_t frame) {
	if (saved.kind == Kind::Empty || saved.frame != frame) return RestoreResult::NotInRing;
	if (!LayoutUnchanged()) {
		++stats_.corrupt;
		return RestoreResult::Corrupt;
	}
	std::memcpy(memory_.At(engine_ + kState), saved.state.data(), saved.state.size());
	for (std::size_t i = 0; i < kPoolCount; ++i) std::memcpy(memory_.At(pools_[i].records), saved.records[i].data(), saved.records[i].size());
	const std::byte* cursor = saved.payload.data();
	for (const Run& run : saved.runs) {
		std::memcpy(memory_.At(run.first), cursor, run.bytes);
		cursor += run.bytes;
	}
	return RestoreResult::Restored;
}

} // namespace sfxt::game
