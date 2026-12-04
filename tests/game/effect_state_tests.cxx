// EffectState (src/game/EffectState): Open's checks, save and restore round trips across create, destroy and reuse,
// the budget, the ring and the battle switches, against FakeEva's pools laid out as the game's.
#include <doctest/doctest.h>

#include "FakeEva.hxx"

#include <variant>

using namespace sfxt::game;
using namespace sfxt::game::test;

namespace {

OpenError OpenFails(const FakeEva& fake) {
	auto opened = EffectState::Open(fake.Memory(), kSteamEffectBuild);
	REQUIRE(std::holds_alternative<OpenError>(opened));
	return std::get<OpenError>(opened);
}

// One effect as the game makes it: the Ecb linked into the live list, one node and two elements, with a seed drawn.
struct Effect {
	GameAddress ecb, node, elements[2];
};
Effect Create(FakeEva& fake, std::uint8_t fill) {
	Effect effect{fake.Alloc(Pool::Effects), fake.Alloc(Pool::Nodes), {fake.Alloc(Pool::Elements), fake.Alloc(Pool::Elements)}};
	fake.Fill(effect.ecb, 0xF0, fill);
	fake.Link(effect.ecb);
	fake.Fill(effect.node, 0x50, fill);
	for (GameAddress element : effect.elements) fake.Fill(element, 0x120, fill);
	fake.DrawSeed();
	return effect;
}
void Destroy(FakeEva& fake, const Effect& effect) {
	fake.Unlink(effect.ecb);
	for (GameAddress element : effect.elements) fake.Free(Pool::Elements, element);
	fake.Free(Pool::Nodes, effect.node);
	fake.Free(Pool::Effects, effect.ecb);
}

} // namespace

TEST_CASE("Open accepts the game's layout in both builds") {
	FakeEva steam;
	Opened(steam);
	FakeEva community(kCommunityEffectBuild);
	Opened(community, kCommunityEffectBuild);
}

TEST_CASE("Open refuses what is not the game's manager") {
	SUBCASE("another vftable") {
		FakeEva fake;
		fake.Store(fake.Manager() + eva::kVftable, GameAddress{0xE00000});
		CHECK(OpenFails(fake) == OpenError::WrongVftable);
	}
	SUBCASE("pools not made") {
		FakeEva fake;
		fake.Store(fake.Manager() + eva::kPoolCounts + 4, std::uint32_t{0});
		CHECK(OpenFails(fake) == OpenError::PoolsNotMade);
	}
	SUBCASE("free stack not after the elements") {
		FakeEva fake;
		eva::PoolHeader header = fake.Header(Pool::Nodes);
		header.freeStack += 4;
		fake.Store(fake.HeaderAt(Pool::Nodes), header);
		CHECK(OpenFails(fake) == OpenError::PoolLayout);
	}
	SUBCASE("a slot twice on the free stack") {
		FakeEva fake;
		const eva::PoolHeader header = fake.Header(Pool::Elements);
		fake.Store(header.freeStack + 4, fake.Load<GameAddress>(header.freeStack));
		CHECK(OpenFails(fake) == OpenError::FreeStackCorrupt);
	}
}

TEST_CASE("an effect created after the saved frame vanishes and its slots go back in the original order") {
	FakeEva fake;
	EffectState state = Opened(fake);
	Create(fake, 0x11);
	const FakeEva atSave = fake;
	REQUIRE(state.Save(10) == SaveResult::Saved);

	const Effect later = Create(fake, 0x22);
	REQUIRE(state.Restore(10) == RestoreResult::Restored);
	CHECK(LiveDifference(fake, atSave).empty());
	CHECK(fake.Header(Pool::Effects).used == 1);
	// The next effect takes exactly the slots the vanished one had, as it would have at frame 10.
	CHECK(fake.Alloc(Pool::Effects) == later.ecb);
	CHECK(fake.Alloc(Pool::Nodes) == later.node);
	CHECK(fake.Alloc(Pool::Elements) == later.elements[0]);
}

TEST_CASE("an effect destroyed after the saved frame comes back byte for byte, its slots reused meanwhile") {
	FakeEva fake;
	EffectState state = Opened(fake);
	const Effect first = Create(fake, 0x33);
	Create(fake, 0x44);
	const FakeEva atSave = fake;
	REQUIRE(state.Save(7) == SaveResult::Saved);

	Destroy(fake, first);
	const Effect reuse = Create(fake, 0x55); // the freed slots, now someone else's bytes
	CHECK(reuse.ecb == first.ecb);
	CHECK(fake.Bytes(first.ecb, 0xF0) != atSave.Bytes(first.ecb, 0xF0));
	REQUIRE(state.Restore(7) == RestoreResult::Restored);
	CHECK(LiveDifference(fake, atSave).empty());
	CHECK(fake.Bytes(first.node, 0x50) == atSave.Bytes(first.node, 0x50));
	CHECK(fake.Load<eva::ListHeader>(fake.Manager() + eva::kLiveList).count == 2);
}

TEST_CASE("the seed comes back, so a re-created effect draws the same one") {
	FakeEva fake;
	EffectState state = Opened(fake);
	REQUIRE(state.Save(1) == SaveResult::Saved);
	const std::uint32_t first = fake.DrawSeed();
	REQUIRE(state.Restore(1) == RestoreResult::Restored);
	CHECK(fake.DrawSeed() == first);
}

TEST_CASE("a frame over the budget is saved without slots and its restore leaves the pools live") {
	FakeEva fake;
	EffectState state = Opened(fake);
	for (std::uint32_t i = 0; i < 2048; ++i) fake.Alloc(Pool::Elements); // 576 KiB of live elements
	CHECK(state.Save(3) == SaveResult::OverBudget);
	CHECK(state.Stats().overBudget == 1);
	CHECK(state.Stats().peakPayload == 2048u * 0x120);
	fake.Fill(fake.Alloc(Pool::Effects), 0xF0, 0x66); // the element pool is full: an Ecb alone
	fake.DrawSeed();
	const auto live = fake.Window();
	CHECK(state.Restore(3) == RestoreResult::OverBudget);
	CHECK(fake.Window() == live);

	// Back under the budget, frames are whole again.
	for (std::uint32_t i = 0; i < 1024; ++i) fake.Free(Pool::Elements, fake.Header(Pool::Elements).elements + i * 0x120);
	const FakeEva atSave = fake;
	REQUIRE(state.Save(4) == SaveResult::Saved);
	Create(fake, 0x77);
	REQUIRE(state.Restore(4) == RestoreResult::Restored);
	CHECK(LiveDifference(fake, atSave).empty());
}

TEST_CASE("the ring keeps the last 16 frames") {
	FakeEva fake;
	EffectState state = Opened(fake);
	std::uint32_t seeds[21];
	for (std::uint32_t frame = 0; frame <= 20; ++frame) {
		seeds[frame] = fake.Load<std::uint32_t>(fake.Manager() + eva::kSeed);
		REQUIRE(state.Save(frame) == SaveResult::Saved);
		fake.DrawSeed();
	}
	CHECK(state.Restore(4) == RestoreResult::NotInRing);  // its slot holds frame 20
	CHECK(state.Restore(30) == RestoreResult::NotInRing); // never saved
	REQUIRE(state.Restore(5) == RestoreResult::Restored);
	CHECK(fake.Load<std::uint32_t>(fake.Manager() + eva::kSeed) == seeds[5]);
	REQUIRE(state.Restore(20) == RestoreResult::Restored);
	CHECK(fake.Load<std::uint32_t>(fake.Manager() + eva::kSeed) == seeds[20]);
}

// The effects on the live list, in its order.
std::vector<GameAddress> LiveEffects(const FakeEva& fake) {
	std::vector<GameAddress> ecbs;
	const GameAddress sentinel = fake.Manager() + eva::kLiveList;
	for (GameAddress link = fake.Load<GameAddress>(sentinel); link != sentinel && ecbs.size() < 300; link = fake.Load<GameAddress>(link))
		ecbs.push_back(link - 4);
	return ecbs;
}

// A stage effect, made inside the live-only scope as the stage's script makes one.
Effect CreateStage(FakeEva& fake, EffectState& state, std::uint8_t fill) {
	state.BeginLiveOnly();
	const Effect effect = Create(fake, fill);
	state.EndLiveOnly();
	return effect;
}

TEST_CASE("a stage effect made after the saved frame survives its restore; the other effects come back") {
	FakeEva fake;
	EffectState state = Opened(fake);
	const Effect vfx = Create(fake, 0x11);
	const auto seed = fake.Load<std::uint32_t>(fake.Manager() + eva::kSeed);
	REQUIRE(state.Save(1) == SaveResult::Saved);
	const Effect stage = CreateStage(fake, state, 0x22);
	CHECK(fake.Load<std::uint32_t>(fake.Manager() + eva::kSeed) == seed); // the stage draws no Vfx seed
	CHECK(state.StageEntries() == std::array<std::uint32_t, 3>{1, 1, 2});
	fake.Fill(vfx.ecb + 0x20, 4, 0x99);         // the Vfx effect moves on
	fake.Fill(stage.ecb + 0x20, 4, 0x77);       // and so does the stage's
	const Effect later = Create(fake, 0x33);    // a Vfx effect born after the frame
	REQUIRE(state.Restore(1) == RestoreResult::Restored);
	CHECK(fake.Bytes(vfx.ecb + 0x20, 1)[0] == std::byte{0x11});   // rewound
	CHECK(fake.Bytes(stage.ecb + 0x20, 1)[0] == std::byte{0x77});  // kept as it is
	CHECK(fake.Bytes(stage.node, 1)[0] == std::byte{0x22});
	CHECK(LiveEffects(fake) == std::vector<GameAddress>{vfx.ecb, stage.ecb});
	CHECK(fake.Header(Pool::Effects).used == 2);
	CHECK(fake.Header(Pool::Elements).used == 4);
	CHECK(fake.Load<std::uint32_t>(fake.Manager() + eva::kLiveList + 8) == 2);
	// The next effect takes the slots the one born after the frame had: nothing of the stage's is handed out.
	const Effect again = Create(fake, 0x44);
	CHECK(again.ecb == later.ecb);
	CHECK(again.node == later.node);
	CHECK(state.Stats().stageRestores == 1);
}

TEST_CASE("a stage effect freed after the saved frame stays freed; its slots are free again") {
	FakeEva fake;
	EffectState state = Opened(fake);
	const Effect stage = CreateStage(fake, state, 0x22);
	const Effect vfx = Create(fake, 0x11);
	REQUIRE(state.Save(1) == SaveResult::Saved);
	state.BeginLiveOnly();
	Destroy(fake, stage);
	state.EndLiveOnly();
	CHECK(state.StageEntries() == std::array<std::uint32_t, 3>{0, 0, 0});
	REQUIRE(state.Restore(1) == RestoreResult::Restored);
	CHECK(LiveEffects(fake) == std::vector<GameAddress>{vfx.ecb});
	CHECK(fake.Header(Pool::Effects).used == 1);
	CHECK(fake.Header(Pool::Nodes).used == 1);
	CHECK(fake.Header(Pool::Elements).used == 2);
}

TEST_CASE("the stage takes its slots from the bottom of the free stacks, so a Vfx effect's freed slots wait for the replay") {
	FakeEva fake;
	EffectState state = Opened(fake);
	const Effect vfx = Create(fake, 0x11);
	REQUIRE(state.Save(1) == SaveResult::Saved);
	Destroy(fake, vfx);                                  // the top of every free stack: the Vfx effect's slots
	const Effect stage = CreateStage(fake, state, 0x22); // the bottom
	CHECK(stage.ecb != vfx.ecb);
	CHECK(stage.node != vfx.node);
	CHECK(fake.Alloc(Pool::Effects) == vfx.ecb); // the top is as the Vfx code left it
	fake.Free(Pool::Effects, vfx.ecb);
	REQUIRE(state.Restore(1) == RestoreResult::Restored);
	CHECK(LiveEffects(fake) == std::vector<GameAddress>{vfx.ecb, stage.ecb});
}

TEST_CASE("a stage effect in a slot the saved frame's other effect needs leaves the pools live") {
	FakeEva fake;
	EffectState state = Opened(fake);
	for (std::uint32_t i = 0; i < 255; ++i) fake.Alloc(Pool::Effects); // a nearly full pool
	const Effect vfx = Create(fake, 0x11);                             // its last Ecb
	REQUIRE(state.Save(1) == SaveResult::Saved);
	Destroy(fake, vfx);
	const Effect stage = CreateStage(fake, state, 0x22); // the only free Ecb is the Vfx effect's
	REQUIRE(stage.ecb == vfx.ecb);
	const std::vector<std::byte> before = fake.Window();
	CHECK(state.Restore(1) == RestoreResult::StageConflict);
	CHECK(fake.Window() == before);
	CHECK(state.Stats().stageConflicts == 1);
}

TEST_CASE("a frame's Vfx effects are saved alike in its first play, where the stage ran, and in its replay") {
	FakeEva fake;
	EffectState state = Opened(fake);
	const Effect old = CreateStage(fake, state, 0x21);
	Create(fake, 0x11);
	REQUIRE(state.Save(1) == SaveResult::Saved);
	// Frame 2's first play: the stage frees its effect and makes another, then a Vfx effect is born.
	state.BeginLiveOnly();
	Destroy(fake, old);
	CreateStage(fake, state, 0x22);
	state.EndLiveOnly();
	const Effect born = Create(fake, 0x33);
	REQUIRE(state.Save(2) == SaveResult::Saved);
	const auto first = state.SavedDigest(2);
	// The replay of frame 2: no stage code runs.
	REQUIRE(state.Restore(1) == RestoreResult::Restored);
	const Effect again = Create(fake, 0x33);
	CHECK(again.ecb == born.ecb);
	CHECK(again.node == born.node);
	CHECK(again.elements[1] == born.elements[1]);
	REQUIRE(state.Save(2) == SaveResult::Saved);
	const auto replayed = state.SavedDigest(2);
	REQUIRE(first);
	REQUIRE(replayed);
	CHECK(replayed->vfxUsed == first->vfxUsed);
	CHECK(replayed->vfxLive == 2);
	CHECK(replayed->value == first->value);
}

TEST_CASE("every effect live when the battle starts is the stage's") {
	FakeEva fake;
	EffectState state = Opened(fake);
	const Effect stage = Create(fake, 0x22);
	state.BeginBattle(0x1234);
	REQUIRE(state.Save(1) == SaveResult::Saved);
	fake.Fill(stage.ecb + 0x20, 4, 0x77);
	REQUIRE(state.Restore(1) == RestoreResult::Restored);
	CHECK(fake.Bytes(stage.ecb + 0x20, 1)[0] == std::byte{0x77});
	CHECK(state.Stats().stageRestores == 1);
	state.Reset();
	CHECK(state.StageEntries() == std::array<std::uint32_t, 3>{0, 0, 0});
}

TEST_CASE("the stage draws its own seeds, the same on two machines whatever their Vfx streams") {
	std::uint32_t drawn[2], reseeded[2];
	for (int machine = 0; machine < 2; ++machine) {
		FakeEva fake;
		EffectState state = Opened(fake);
		fake.Store(fake.Manager() + eva::kSeed, std::uint32_t{0x1000u + 77u * machine}); // each process's own history
		const Effect early = Create(fake, 0x22);                                           // made with the stage
		state.BeginBattle(0xABCD);
		reseeded[machine] = fake.Load<std::uint32_t>(early.ecb + eva::kEcbSeed);
		fake.Store(fake.Manager() + eva::kSeed, std::uint32_t{0x5000u + 13u * machine}); // two predictions apart
		const auto vfxSeed = fake.Load<std::uint32_t>(fake.Manager() + eva::kSeed);
		state.BeginLiveOnly();
		drawn[machine] = fake.DrawSeed();
		state.EndLiveOnly();
		CHECK(fake.Load<std::uint32_t>(fake.Manager() + eva::kSeed) == vfxSeed);
	}
	CHECK(reseeded[0] == reseeded[1]);
	CHECK(drawn[0] == drawn[1]);
}

TEST_CASE("a pool header that moved after Open makes the frame unusable instead of writing through it") {
	FakeEva fake;
	EffectState state = Opened(fake);
	REQUIRE(state.Save(1) == SaveResult::Saved);
	eva::PoolHeader header = fake.Header(Pool::Effects);
	header.elements += 0x10;
	fake.Store(fake.HeaderAt(Pool::Effects), header);
	const auto live = fake.Window();
	CHECK(state.Save(2) == SaveResult::Corrupt);
	CHECK(state.Restore(1) == RestoreResult::Corrupt);
	CHECK(state.Restore(2) == RestoreResult::NotInRing);
	CHECK(fake.Window() == live);
	CHECK(state.Stats().corrupt == 2);
}
