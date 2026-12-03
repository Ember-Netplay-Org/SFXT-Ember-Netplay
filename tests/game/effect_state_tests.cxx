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

TEST_CASE("a stage effect forgets the frames saved before it; the frames saved after it restore") {
	FakeEva fake;
	EffectState state = Opened(fake);
	REQUIRE(state.Save(1) == SaveResult::Saved);
	REQUIRE(state.Save(2) == SaveResult::Saved);
	state.ForgetSavedFrames();
	CHECK(state.Restore(1) == RestoreResult::NotInRing);
	CHECK(state.Restore(2) == RestoreResult::NotInRing);
	CHECK(state.Save(3) == SaveResult::Saved);
	CHECK(state.Restore(3) == RestoreResult::Restored);
	CHECK(state.Stats().saves == 3); // the battle's counts are kept
	state.Reset();
	CHECK(state.Restore(3) == RestoreResult::NotInRing);
	CHECK(state.Stats().saves == 0);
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
