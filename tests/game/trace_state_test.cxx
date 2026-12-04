// TraceState (src/game/battle/TraceState): the sword trails' engine (XG::Eva::EmTraceEngine) saved with a frame and put
// back by a restore. Without it a restore left every trace as the last update left it and each replayed update ticked
// it again: after a load d frames back a trace had been ticked d times too many and its Vfx object died early (the
// in-game synctest at depth 2 and deeper: a container's slot dead one update early, MSR/0 frame 1122). A fake engine laid
// out as the game's (four pool headers in the engine, each pool one block of entries then a 16-byte run record per
// entry, free and live runs on lists through sentinels in the header), driven with the game's own rules, against what
// the frame held.
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <variant>
#include <vector>

#include "game/battle/TraceState.hxx"
#include "test_support.hxx"

using namespace sfxt::game;
namespace te = sfxt::game::trace_engine;

namespace {

constexpr GameAddress kBase = 0x20000000, kEngine = kBase + 0x100, kVftable = 0x00E4CAF4;
constexpr std::array<std::uint32_t, te::kPoolCount> kCapacities{4, 8, 1024, 16};

class FakeTraceEngine {
public:
	FakeTraceEngine() : window_(0x100000) {
		memory_.hostOffset = reinterpret_cast<std::uintptr_t>(window_.data()) - kBase;
		Store(kEngine + te::kVftable, kVftable);
		GameAddress next = kBase + 0x1000;
		for (std::size_t i = 0; i < te::kPoolCount; ++i) {
			const GameAddress h = te::PoolAt(kEngine, i), cap = kCapacities[i];
			Store(h + te::kBlock, next);
			Store(h + te::kEntries, next);
			Store(h + te::kRecords, next + cap * te::kEntrySizes[i]);
			Store(h + te::kCapacity, cap);
			// One free run of every entry; an empty live list.
			const GameAddress run = Records(i);
			Store(run + te::kRunFirst, next);
			Store(run + te::kRunCount, cap);
			Link(h + 0x10, run, h + 0x20);
			Link(h + 0x30, h + 0x40, h + 0x40);
			next += cap * (te::kEntrySizes[i] + static_cast<GameAddress>(te::kRecordSize));
			next = (next + 0xF) & ~GameAddress{0xF};
		}
	}
	GameMemory Memory() const { return memory_; }
	template <class T> T Load(GameAddress a) const { return memory_.Load<T>(a); }
	template <class T> void Store(GameAddress a, T v) { memory_.Store(a, v); }

	// The engine's allocation (S 0x5870E0 / 0x587180): `count` entries from the first free run long enough, its record
	// at the head of the live list. The entries' first address.
	GameAddress Alloc(std::size_t pool, std::uint32_t count) {
		const GameAddress h = te::PoolAt(kEngine, pool);
		for (GameAddress free = Load<GameAddress>(h + 0x1C); free != h + 0x20; free = Load<GameAddress>(free + te::kRunNext)) {
			const std::uint32_t have = Load<std::uint32_t>(free + te::kRunCount);
			if (have < count) continue;
			const GameAddress first = Load<GameAddress>(free + te::kRunFirst);
			if (have == count) { // used up: off its list and zeroed (S 0x586AB0)
				Unlink(free);
				for (GameAddress word = 0; word < te::kRecordSize; word += 4) Store<std::uint32_t>(free + word, 0);
			} else {
				Store(free + te::kRunFirst, first + count * te::kEntrySizes[pool]);
				Store(free + te::kRunCount, have - count);
			}
			const GameAddress run = UnusedRecord(pool);
			Store(run + te::kRunFirst, first);
			Store(run + te::kRunCount, count);
			Link(h + 0x30, run, Load<GameAddress>(h + 0x3C));
			Store(h + te::kLiveCount, Load<std::uint32_t>(h + te::kLiveCount) + count);
			return first;
		}
		return 0;
	}
	// The engine's free (S 0x5864E0): the run off the live list, onto the free list's head.
	void Free(std::size_t pool, GameAddress first) {
		const GameAddress h = te::PoolAt(kEngine, pool);
		for (GameAddress run = Load<GameAddress>(h + 0x3C); run != h + 0x40; run = Load<GameAddress>(run + te::kRunNext)) {
			if (Load<GameAddress>(run + te::kRunFirst) != first) continue;
			Unlink(run);
			Link(h + 0x10, run, Load<GameAddress>(h + 0x1C));
			Store(h + te::kLiveCount, Load<std::uint32_t>(h + te::kLiveCount) - Load<std::uint32_t>(run + te::kRunCount));
			return;
		}
	}
	// What a restore must give back: the engine's words, every run record and the live runs' entries.
	std::vector<std::byte> Image() const {
		std::vector<std::byte> image(window_.begin() + (kEngine - kBase) + te::kState, window_.begin() + (kEngine - kBase) + te::kStateEnd);
		for (std::size_t i = 0; i < te::kPoolCount; ++i) {
			const GameAddress h = te::PoolAt(kEngine, i);
			const std::byte* records = memory_.At(Records(i));
			image.insert(image.end(), records, records + kCapacities[i] * te::kRecordSize);
			for (GameAddress run = Load<GameAddress>(h + 0x3C); run != h + 0x40; run = Load<GameAddress>(run + te::kRunNext)) {
				const std::byte* entries = memory_.At(Load<GameAddress>(run + te::kRunFirst));
				image.insert(image.end(), entries, entries + Load<std::uint32_t>(run + te::kRunCount) * te::kEntrySizes[i]);
			}
		}
		return image;
	}
	GameAddress Records(std::size_t pool) const { return Load<GameAddress>(te::PoolAt(kEngine, pool) + te::kRecords); }

private:
	GameAddress UnusedRecord(std::size_t pool) const {
		for (std::uint32_t i = 0; i < kCapacities[pool]; ++i) {
			const GameAddress run = Records(pool) + i * static_cast<GameAddress>(te::kRecordSize);
			if (!Load<std::uint32_t>(run + te::kRunCount)) return run;
		}
		return 0;
	}
	// `run` between `prev` and `next` ({first, count, prev +0x8, next +0xC}).
	void Link(GameAddress prev, GameAddress run, GameAddress next) {
		Store(prev + te::kRunNext, run);
		Store(run + 0x8, prev);
		Store(run + te::kRunNext, next);
		Store(next + 0x8, run);
	}
	void Unlink(GameAddress run) {
		const GameAddress prev = Load<GameAddress>(run + 0x8), next = Load<GameAddress>(run + te::kRunNext);
		Store(prev + te::kRunNext, next);
		Store(next + 0x8, prev);
	}

	std::vector<std::byte> window_;
	GameMemory memory_;
};

TraceState Opened(FakeTraceEngine& e) {
	std::variant<TraceState, OpenError> opened = TraceState::Open(e.Memory(), kEngine, kVftable);
	CHECK(std::holds_alternative<TraceState>(opened));
	return std::move(std::get<TraceState>(opened));
}

// A trace's state: its control block, its lines and the lines' points, each ticked by every update.
struct Trace {
	GameAddress block, lines, points;
};
Trace MakeTrace(FakeTraceEngine& e, std::uint32_t lines) {
	Trace t{e.Alloc(0, 1), e.Alloc(1, lines), e.Alloc(2, lines * 4)};
	CHECK(t.block && t.lines && t.points);
	e.Store<std::uint32_t>(t.block + 0x10, 0);
	return t;
}
void Tick(FakeTraceEngine& e, const Trace& t) {
	e.Store(t.block + 0x10, e.Load<std::uint32_t>(t.block + 0x10) + 1); // its age
	e.Store(t.points, e.Load<float>(t.points) + 0.5f);
}

void ATraceTickedAfterTheFrameComesBackAsSaved() {
	FakeTraceEngine e;
	TraceState state = Opened(e);
	const Trace t = MakeTrace(e, 2);
	Tick(e, t);
	CHECK(state.Save(10) == SaveResult::Saved);
	const std::vector<std::byte> saved = e.Image();
	Tick(e, t); // the first play's updates of 10 and 11
	Tick(e, t);
	CHECK(state.Restore(10) == RestoreResult::Restored);
	CHECK(e.Image() == saved);
	CHECK_EQ(e.Load<std::uint32_t>(t.block + 0x10), 1u); // one tick, not three: the replay ticks it from here
}

void ATraceMadeAfterTheFrameVanishesAndOneDestroyedComesBack() {
	FakeTraceEngine e;
	TraceState state = Opened(e);
	const Trace old = MakeTrace(e, 1);
	Tick(e, old);
	CHECK(state.Save(20) == SaveResult::Saved);
	const std::vector<std::byte> saved = e.Image();
	MakeTrace(e, 3);          // born after the frame
	e.Free(2, old.points);    // the old trace ends: its runs freed and their entries reused
	e.Free(1, old.lines);
	e.Free(0, old.block);
	MakeTrace(e, 1);
	CHECK(state.Restore(20) == RestoreResult::Restored);
	CHECK(e.Image() == saved);
	const GameAddress liveHead = te::PoolAt(kEngine, 0) + te::kLiveFirst;
	CHECK_EQ(e.Load<GameAddress>(e.Load<GameAddress>(liveHead) + te::kRunFirst), old.block);
}

void FramesKeepTheirOwnState() {
	FakeTraceEngine e;
	TraceState state = Opened(e);
	const Trace t = MakeTrace(e, 1);
	std::array<std::vector<std::byte>, 3> images;
	for (std::uint32_t f = 0; f < 3; ++f) {
		CHECK(state.Save(30 + f) == SaveResult::Saved);
		images[f] = e.Image();
		Tick(e, t);
	}
	CHECK(state.Restore(31) == RestoreResult::Restored); // a load two frames back
	CHECK(e.Image() == images[1]);
	CHECK(state.Restore(30) == RestoreResult::Restored);
	CHECK(e.Image() == images[0]);
	CHECK(state.Restore(30 + static_cast<std::uint32_t>(kRollbackWindowFrames)) == RestoreResult::NotInRing);
	CHECK(state.Restore(29) == RestoreResult::NotInRing);
	CHECK_EQ(state.Stats().saves, 3u);
	CHECK_EQ(state.Stats().restores, 2u);
}

void RefusalsLeaveTheEngineAlone() {
	{
		FakeTraceEngine e;
		CHECK(std::get<OpenError>(TraceState::Open(e.Memory(), kEngine, kVftable + 4)) == OpenError::WrongVftable);
		e.Store<GameAddress>(te::PoolAt(kEngine, 2) + te::kBlock, 0);
		CHECK(std::get<OpenError>(TraceState::Open(e.Memory(), kEngine, kVftable)) == OpenError::PoolsNotMade);
	}
	{
		FakeTraceEngine e;
		e.Store<std::uint32_t>(te::PoolAt(kEngine, 1) + te::kCapacity, 9); // the records not where the capacity puts them
		CHECK(std::get<OpenError>(TraceState::Open(e.Memory(), kEngine, kVftable)) == OpenError::PoolLayout);
	}
	{
		FakeTraceEngine e;
		TraceState state = Opened(e);
		MakeTrace(e, 1);
		const GameAddress h = te::PoolAt(kEngine, 1);
		const GameAddress run = e.Load<GameAddress>(h + te::kLiveFirst);
		e.Store(run + te::kRunNext, run); // a list that loops
		CHECK(state.Save(40) == SaveResult::Corrupt);
		CHECK(state.Restore(40) == RestoreResult::NotInRing);
		CHECK_EQ(state.Stats().corrupt, 1u);
	}
}

// Every entry of every pool live: a frame still saves whole.
void FullPoolsSaveWhole() {
	FakeTraceEngine e;
	TraceState state = Opened(e);
	for (std::size_t pool = 0; pool < te::kPoolCount; ++pool) {
		const GameAddress first = e.Alloc(pool, kCapacities[pool]);
		CHECK(first);
		e.Store<std::uint32_t>(first, 7);
	}
	CHECK(state.Save(50) == SaveResult::Saved);
	const std::vector<std::byte> saved = e.Image();
	e.Store<std::uint32_t>(e.Load<GameAddress>(te::PoolAt(kEngine, 2) + te::kEntries), 8);
	CHECK(state.Restore(50) == RestoreResult::Restored);
	CHECK(e.Image() == saved);
}

// A save keeps only the records on the lists; a record that joined a list after the frame is zero again after the
// restore, and one whose list no longer walks when the restore comes still leaves every record as the frame had it.
void OnlyListedRecordsAreSavedAndEveryOtherComesBackZero() {
	FakeTraceEngine e;
	TraceState state = Opened(e);
	MakeTrace(e, 2);
	CHECK(state.Save(60) == SaveResult::Saved);
	const std::vector<std::byte> saved = e.Image();
	const Trace later = MakeTrace(e, 5); // three more records in use, the free runs moved
	e.Free(1, later.lines);
	CHECK(state.Restore(60) == RestoreResult::Restored);
	CHECK(e.Image() == saved);
	CHECK_EQ(state.Stats().unwalkable, 0u);
	MakeTrace(e, 1);
	const GameAddress h = te::PoolAt(kEngine, 2);
	const GameAddress run = e.Load<GameAddress>(h + te::kLiveFirst);
	e.Store(run + te::kRunNext, run);    // the list loops when the restore comes
	CHECK(state.Restore(60) == RestoreResult::Restored);
	CHECK(e.Image() == saved);
	CHECK_EQ(state.Stats().unwalkable, 1u);
}

} // namespace

int main() {
	ATraceTickedAfterTheFrameComesBackAsSaved();
	ATraceMadeAfterTheFrameVanishesAndOneDestroyedComesBack();
	FramesKeepTheirOwnState();
	RefusalsLeaveTheEngineAlone();
	FullPoolsSaveWhole();
	OnlyListedRecordsAreSavedAndEveryOtherComesBackZero();
	return 0;
}
