#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <variant>
#include <vector>

#include "EffectState.hxx"
#include "GameMemory.hxx"
#include "RollbackWindow.hxx"

// The sword trails' engine as part of the rollback state: XG::Eva::EmTraceEngine (one global object, S 0x11CFFA0 /
// C 0x11C9DA0; EmTraceEngine_GlobalCtor S 0x77E8A0), the second effect engine beside the Eva manager (EffectState), used
// only by Vfx::Impl::TraceVisualComponent. A trace visual creates a trace at its spawn (engine slot 2), ticks it every
// simulated update (its slot 15 -> engine slot 5) and is dead when the trace has nothing left to draw or its age passes the
// resource's length (its slot 9); the kill destroys it (slot 17 -> engine slot 3).
//
// Before 2026-12-04 nothing saved the engine: a restore put the Vfx objects back (their arena: age, alive) but left each
// trace as the last update left it, and every replayed update ticked it again, so after a load d frames back a trace had
// been ticked d times too many and ran out early. The in-game synctest met it at depth 2 and deeper only (desktop, MSR/0
// N = 2 frame 1122, UWZ N = 2 1152, JUR N = 4 1462: a Vfx container's slot dead one update early, its age one tick behind
// the first play's); at depth 1 the one extra tick never reached a trace's end before its age did.
//
// The engine keeps four pools, each a header inside the engine object and one heap block made at the engine's init
// (S 0x586950 for 64-byte entries, S 0x5865F0 for 128, S 0x5867F0 for 336): `capacity` entries, then one 16-byte run
// record per entry. Allocation takes runs of consecutive entries; a run record {first entry, count, prev, next} sits on the
// free-run list or the live-run list, both doubly linked through sentinels inside the header, and a record not on either
// is all zero (S 0x586AB0). Pool 0 holds the traces' control blocks (vftable EmTraceCtrlBlock), pool 1 their lines (a run
// per trace), pools 2 and 3 the lines' points. Every pointer in it points into the engine or its blocks, and resource data
// stays loaded for the battle, so a byte copy is exact: each save keeps the engine's words from +0x4 to its critical
// section (+0x184: the four headers and the engine's own counters), the run records on the two lists and the entries of
// every live run; a restore zeroes the records on the lists it finds, then writes the saved ones back. That is every
// record: a record is handed out by a cursor that skips the ones in use (S 0x5874F0: count != 0) and is zeroed when it
// leaves its list (S 0x586AB0), so one on neither list is all zero, and a list that does not walk falls back to zeroing
// the pool's whole record block. Free entries keep their bytes (an allocation initialises what it hands out). Each frame
// of the ring holds room for every entry and record (about 1.1 MiB: 18 MiB for the window), so no frame is too large to
// save; a save copies the listed records (16 bytes each) and the live entries only. Before 2026-12-04 it copied all
// 100 KiB of records, 0.3-0.45 ms of the worst depth-8 frame.
//
// The lists, per pool header (S 0x586680 makes them): four sentinel records, the free list from +0x10 (its first run at
// +0x1C) to +0x20, the live list from +0x30 (first at +0x3C) to +0x40; a record's prev at +8, next at +0xC.
//
// No allocation after Open; no Win32. The caller holds the engine's critical section (+0x184) around Save and Restore.
namespace sfxt::game {

namespace trace_engine {
constexpr GameAddress kVftable = 0x00, kState = 0x04, kStateEnd = 0x184, kLock = 0x184;
constexpr std::size_t kPoolCount = 4;
constexpr GameAddress kPoolStride = 0x5C;
// A pool header's words.
constexpr GameAddress kBlock = 0x00, kEntries = 0x04, kRecords = 0x08, kFreeFirst = 0x1C, kFreeEnd = 0x20,
                      kLiveFirst = 0x3C, kLiveEnd = 0x40, kCapacity = 0x50, kLiveCount = 0x54;
constexpr std::size_t kRecordSize = 16;
// A run record's words.
constexpr GameAddress kRunFirst = 0x0, kRunCount = 0x4, kRunNext = 0xC;
constexpr std::array<std::uint32_t, kPoolCount> kEntrySizes{64, 128, 336, 64};
constexpr GameAddress PoolAt(GameAddress engine, std::size_t pool) {
	return engine + kState + static_cast<GameAddress>(pool) * kPoolStride;
}
} // namespace trace_engine

struct TraceStateStats {
	std::uint32_t saves = 0, restores = 0, corrupt = 0;
	std::uint32_t missed = 0;     // restores of a frame not saved whole (not in the ring, or corrupt)
	std::uint32_t unwalkable = 0; // restores that met a pool's lists not walking and zeroed its whole record block
	std::uint32_t peakLive = 0;   // most live runs in a saved frame
	std::size_t peakPayload = 0;  // largest frame's live entry bytes
};

class TraceState {
public:
	// Checks the engine (vftable, each pool's block layout), then reserves the whole ring.
	static std::variant<TraceState, OpenError> Open(GameMemory memory, GameAddress engine, GameAddress vftable);

	SaveResult Save(std::uint32_t frame);
	RestoreResult Restore(std::uint32_t frame);
	void ForgetSaves();
	// A new battle: forgets every saved frame and the counts.
	void Reset();
	const TraceStateStats& Stats() const { return stats_; }

private:
	struct Pool {
		GameAddress header = 0;
		GameAddress block = 0, entries = 0, records = 0;
		std::uint32_t capacity = 0, entrySize = 0;
	};
	struct Run {
		GameAddress first = 0;
		std::uint32_t bytes = 0;
	};
	struct Record {
		GameAddress at = 0;
		std::array<std::byte, trace_engine::kRecordSize> bytes{};
	};
	enum class Kind : std::uint8_t { Empty, Saved };
	struct Frame {
		std::uint32_t frame = 0;
		Kind kind = Kind::Empty;
		std::vector<std::byte> state;   // the engine's +0x4..+0x184
		std::vector<Record> records;    // the run records on the pools' lists (every other record is zero)
		std::vector<Run> runs;          // the live runs, in pool then list order
		std::vector<std::byte> payload; // their entries, in the same order
	};
	enum class List : std::uint8_t { Free, Live };

	TraceState(GameMemory memory, GameAddress engine, const std::array<Pool, trace_engine::kPoolCount>& pools);
	bool LayoutUnchanged() const;
	// Calls visit(record, first entry, entry count) for each run on one of pool p's lists, walked from its head sentinel to
	// its end sentinel: each record one of the pool's own, each run inside the pool, no more runs than entries (a cycle is
	// not a list). False when the list does not walk so.
	template <typename Visit>
	bool WalkList(const Pool& p, List list, Visit&& visit) const;
	bool CollectRuns(Frame& saved) const;
	void ClearListedRecords();
	RestoreResult Apply(const Frame& saved, std::uint32_t frame);
	Frame& SlotFor(std::uint32_t frame) { return ring_[frame % kRollbackWindowFrames]; }

	GameMemory memory_;
	GameAddress engine_;
	std::array<Pool, trace_engine::kPoolCount> pools_;
	std::vector<Frame> ring_;
	std::vector<GameAddress> listed_; // ClearListedRecords' scratch, reserved at Open
	TraceStateStats stats_;
};

} // namespace sfxt::game
