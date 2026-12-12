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
	std::size_t recordsAtMost = 0, entryBytes = 0;
	for (const Pool& p : pools_) {
		recordsAtMost += p.capacity;
		entryBytes += p.capacity * p.entrySize;
	}
	for (Frame& f : ring_) {
		f.state.resize(kStateEnd - kState);
		f.records.reserve(recordsAtMost);
		f.runs.reserve(recordsAtMost);
		f.payload.resize(entryBytes); // every entry live: a frame always fits
	}
	listed_.reserve(recordsAtMost);
}

void TraceState::ForgetSaves() {
	for (Frame& f : ring_) f.kind = Kind::Empty;
}

void TraceState::Reset() {
	ForgetSaves();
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

template <typename Visit>
bool TraceState::WalkList(const Pool& p, List list, Visit&& visit) const {
	const GameAddress end = p.header + (list == List::Live ? kLiveEnd : kFreeEnd);
	std::uint32_t walked = 0;
	for (GameAddress record = memory_.Load<GameAddress>(p.header + (list == List::Live ? kLiveFirst : kFreeFirst)); record != end;
	     record = memory_.Load<GameAddress>(record + kRunNext)) {
		if (record < p.records || (record - p.records) % kRecordSize || (record - p.records) / kRecordSize >= p.capacity ||
		    ++walked > p.capacity)
			return false;
		const GameAddress first = memory_.Load<GameAddress>(record + kRunFirst);
		const std::uint32_t count = memory_.Load<std::uint32_t>(record + kRunCount);
		// The game unlinks a free run it used up (S 0x5870E0); an empty one is tolerated on the free list all the same.
		if (first < p.entries || (first - p.entries) % p.entrySize || (count == 0 && list == List::Live) ||
		    (first - p.entries) / p.entrySize + count > p.capacity)
			return false;
		visit(record, first, count);
	}
	return true;
}

// Both lists of every pool: the records with their bytes, and the live runs.
bool TraceState::CollectRuns(Frame& saved) const {
	saved.records.clear();
	saved.runs.clear();
	for (const Pool& p : pools_) {
		const auto keep = [&](GameAddress record, GameAddress, std::uint32_t) {
			Record& r = saved.records.emplace_back();
			r.at = record;
			std::memcpy(r.bytes.data(), memory_.At(record), kRecordSize);
		};
		const auto keepLive = [&](GameAddress record, GameAddress first, std::uint32_t count) {
			keep(record, first, count);
			saved.runs.push_back({first, count * p.entrySize});
		};
		if (!WalkList(p, List::Free, keep) || !WalkList(p, List::Live, keepLive)) return false;
	}
	return true;
}

// Every record the pools' lists hold now, zeroed (a pool whose lists do not walk: its whole record block), so that after
// the saved records are written back every record off the saved lists is zero, as the game keeps it.
void TraceState::ClearListedRecords() {
	for (const Pool& p : pools_) {
		// Collected first: zeroing a record inside the walk would cut the list being walked.
		listed_.clear();
		const auto note = [&](GameAddress record, GameAddress, std::uint32_t) { listed_.push_back(record); };
		if (WalkList(p, List::Free, note) && WalkList(p, List::Live, note)) {
			for (GameAddress record : listed_) std::memset(memory_.At(record), 0, kRecordSize);
		} else {
			std::memset(memory_.At(p.records), 0, std::size_t{p.capacity} * kRecordSize);
			++stats_.unwalkable;
		}
	}
}

SaveResult TraceState::Save(std::uint32_t frame) {
	Frame& saved = SlotFor(frame);
	saved.kind = Kind::Empty;
	saved.frame = frame;
	if (!LayoutUnchanged() || !CollectRuns(saved)) {
		++stats_.corrupt;
		return SaveResult::Corrupt;
	}
	std::size_t bytes = 0;
	for (const Run& run : saved.runs) bytes += run.bytes;
	++stats_.saves;
	std::memcpy(saved.state.data(), memory_.At(engine_ + kState), saved.state.size());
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
	ClearListedRecords(); // before the headers go back: the lists walked are the ones the records now hold
	std::memcpy(memory_.At(engine_ + kState), saved.state.data(), saved.state.size());
	for (const Record& r : saved.records) std::memcpy(memory_.At(r.at), r.bytes.data(), kRecordSize);
	const std::byte* cursor = saved.payload.data();
	for (const Run& run : saved.runs) {
		std::memcpy(memory_.At(run.first), cursor, run.bytes);
		cursor += run.bytes;
	}
	return RestoreResult::Restored;
}

} // namespace sfxt::game
