// EffectState against a full-copy oracle: a fixed-seed random run of creates, destroys, reuse, byte writes and seed
// draws, saving every frame and rolling back 1 to 15 frames at random; after every restore the pools must match the
// full copy taken when that frame was saved (FakeEva's LiveDifference).
#include <doctest/doctest.h>

#include "FakeEva.hxx"

#include <map>
#include <random>
#include <variant>

using namespace sfxt::game;
using namespace sfxt::game::test;

namespace {

// What the run has allocated, per pool. Caps keep every frame under kFramePayloadBudget:
// 200 x 0xF0 + 800 x 0x50 + 1,400 x 0x120 = 515,200 bytes.
struct Model {
	std::vector<GameAddress> live[eva::kPoolCount];
};
constexpr std::size_t kCaps[eva::kPoolCount] = {200, 800, 1400};

struct Run {
	FakeEva fake;
	EffectState state = Opened(fake);
	Model model;
	std::mt19937 rng{20261203};

	std::uint32_t Below(std::size_t n) { return static_cast<std::uint32_t>(rng() % n); }

	void Allocate(Pool pool) {
		auto& live = model.live[static_cast<std::size_t>(pool)];
		if (live.size() == kCaps[static_cast<std::size_t>(pool)]) return;
		const GameAddress slot = fake.Alloc(pool);
		REQUIRE(slot != 0);
		fake.Fill(slot, eva::kPoolSpecs[static_cast<std::size_t>(pool)].entrySize, static_cast<std::uint8_t>(rng()));
		if (pool == Pool::Effects) fake.Link(slot);
		live.push_back(slot);
	}
	void Release(Pool pool) {
		auto& live = model.live[static_cast<std::size_t>(pool)];
		if (live.empty()) return;
		const std::size_t at = Below(live.size());
		if (pool == Pool::Effects) fake.Unlink(live[at]);
		fake.Free(pool, live[at]);
		live.erase(live.begin() + static_cast<std::ptrdiff_t>(at));
	}
	// A tick's writes: one dword somewhere in a live slot (an Ecb's live-list link at +4..+11 excepted).
	void Write() {
		const std::size_t pool = Below(eva::kPoolCount);
		const auto& live = model.live[pool];
		if (live.empty()) return;
		GameAddress offset = Below(eva::kPoolSpecs[pool].entrySize / 4) * 4;
		if (pool == 0 && offset >= 4 && offset < 12) offset = 12;
		fake.Store(live[Below(live.size())] + offset, static_cast<std::uint32_t>(rng()));
	}
};

} // namespace

TEST_CASE("random create, destroy and reuse with rollbacks match a full copy of every saved frame") {
	Run run;
	struct Saved {
		FakeEva copy;
		Model model;
	};
	std::map<std::uint32_t, Saved> oracle;
	std::uint32_t frame = 0, restores = 0, deepest = 0;
	REQUIRE(run.state.Save(frame) == SaveResult::Saved);
	oracle.emplace(frame, Saved{run.fake, run.model});

	for (int step = 0; step < 20000; ++step) {
		switch (run.Below(12)) {
		case 0: case 1: run.Allocate(Pool::Effects); break;
		case 2: run.Release(Pool::Effects); break;
		case 3: run.Allocate(Pool::Nodes); break;
		case 4: run.Release(Pool::Nodes); break;
		case 5: case 6: run.Allocate(Pool::Elements); break;
		case 7: run.Release(Pool::Elements); break;
		case 8: run.Write(); break;
		case 9: run.fake.DrawSeed(); break;
		default: { // the frame ends: save the next one, and sometimes roll back
			REQUIRE(run.state.Save(++frame) == SaveResult::Saved);
			oracle.insert_or_assign(frame, Saved{run.fake, run.model});
			oracle.erase(oracle.begin(), oracle.lower_bound(frame >= kRollbackWindowFrames - 1 ? frame - (kRollbackWindowFrames - 1) : 0));
			if (run.Below(8) != 0 || oracle.size() < 2) break; // about 16 frames kept between rollbacks
			const std::uint32_t depth = 1 + run.Below((std::min)(oracle.size() - 1, std::size_t{15}));
			const std::uint32_t target = frame - depth;
			REQUIRE(oracle.count(target) == 1);
			REQUIRE(run.state.Restore(target) == RestoreResult::Restored);
			INFO("restore of frame ", target, " from ", frame);
			REQUIRE(LiveDifference(run.fake, oracle.at(target).copy).empty());
			run.model = oracle.at(target).model;
			oracle.erase(oracle.upper_bound(target), oracle.end());
			frame = target;
			++restores;
			deepest = (std::max)(deepest, depth);
		}
		}
	}
	CHECK(restores > 300);
	CHECK(deepest == 15);
	CHECK(run.state.Stats().overBudget == 0);
	CHECK(run.state.Stats().corrupt == 0);
}
