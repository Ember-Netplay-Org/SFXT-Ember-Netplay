// VfxSlots (src/game/battle/VfxSlots): a Vfx container's free-slot stack, laid out as the game's, saved and put back in
// its order after a restore gave the born-after objects' slots back in list order, and an owed reclaim given back again.
#include <cstdint>
#include <cstdio>
#include <memory>

#include "FakeBattle.hxx"
#include "game/battle/VfxSlots.hxx"

using namespace sfxt_test;
namespace slots = sfxt::game::vfx_slots;

namespace {

constexpr std::uint16_t kCapacity = 8;

struct Battle {
	FakeVtables image;
	BattleAddresses a;
	FakeSystem system;
	FakeObject<0x8C0> container;
	std::array<std::uint32_t, kCapacity> controls{}; // each object's control block (its address is all the stack keeps)

	Battle() {
		a.objects.vfxContainer = image.Add({nullptr});
		container.SetVtable(a.objects.vfxContainer, image);
		system.actors.Set({container.Ptr()});
		container.Set<std::uint16_t>(slots::kCapacity, kCapacity);
		for (std::uint32_t i = 0; i < kCapacity; ++i) {
			container.Set<std::uint32_t>(slots::kEntries + i * slots::kEntrySize, Object(i));
			container.Set<std::uint32_t>(slots::kEntries + i * slots::kEntrySize + 4,
			                             static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&controls[i])));
		}
	}
	static std::uint32_t Object(std::uint32_t i) { return 0x1000 + 0x100 * i; }
	std::uintptr_t Address() { return reinterpret_cast<std::uintptr_t>(container.Ptr()); }
	BattleSystem View() { return system.View(a, image); }
	std::uint16_t NextFree() const { return container.Get<std::uint16_t>(slots::kNextFree); }
	std::uint32_t ObjectAt(std::size_t i) const { return container.Get<std::uint32_t>(slots::kEntries + i * slots::kEntrySize); }
	std::uint32_t ControlAt(std::size_t i) const { return container.Get<std::uint32_t>(slots::kEntries + i * slots::kEntrySize + 4); }
	// The game's spawn and give-back.
	std::uint32_t Spawn() { const std::uint16_t i = NextFree(); container.Set<std::uint16_t>(slots::kNextFree, i + 1); return ObjectAt(i); }
	void Give(std::uint32_t object) {
		const std::uint16_t i = NextFree() - 1;
		container.Set<std::uint16_t>(slots::kNextFree, i);
		container.Set<std::uint32_t>(slots::kEntries + i * slots::kEntrySize, object);
		container.Set<std::uint32_t>(slots::kEntries + i * slots::kEntrySize + 4,
		                             static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&controls[(object - 0x1000) / 0x100])));
	}
	// Every entry keeps its own object's control block.
	bool PairsWhole() const {
		for (std::size_t i = 0; i < kCapacity; ++i) {
			if (ControlAt(i) != static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&controls[(ObjectAt(i) - 0x1000) / 0x100])))
				return false;
		}
		return true;
	}
};

// Two objects spawned in one update; the restore gives them back in list (spawn) order, reversed on the stack.
void ARestorePutsTheFreeOrderBack() {
	auto b = std::make_unique<Battle>();
	VfxSlots vfx;
	b->Spawn();
	vfx.Save(10, b->View());
	const std::uint32_t first = b->Spawn(), second = b->Spawn();
	b->Give(first); // the container's restore, in list order
	b->Give(second);
	CHECK_EQ(b->ObjectAt(b->NextFree()), second); // the replay would take the other slot first
	const VfxSlotsRestore r = vfx.Restore(10);
	CHECK_EQ(r.containers, 1);
	CHECK_EQ(r.unknown, 0);
	CHECK_EQ(b->NextFree(), 1);
	CHECK_EQ(b->Spawn(), first);
	CHECK_EQ(b->Spawn(), second);
	CHECK(b->PairsWhole());
}

// An object reclaimed after the saved frame leaves the free region at the restore and is given back by the replay.
void AnOwedReclaimLeavesTheFreeRegionUntilGivenBack() {
	auto b = std::make_unique<Battle>();
	VfxSlots vfx;
	const std::uint32_t held = b->Spawn();
	vfx.Save(20, b->View());
	b->Give(held); // the first play's reclaim in the update of 21
	CHECK_EQ(vfx.Restore(20).containers, 1);
	CHECK_EQ(b->NextFree(), 1); // as saved: the held object's slot is not free
	CHECK(b->ObjectAt(b->NextFree()) != held);
	vfx.GiveBack(b->Address(), held); // the replay of the reclaim
	CHECK_EQ(b->NextFree(), 0);
	CHECK_EQ(b->ObjectAt(0), held);
	CHECK(b->PairsWhole());
	CHECK_EQ(vfx.Restore(99).containers, 0); // never saved
}

} // namespace

int main() {
	ARestorePutsTheFreeOrderBack();
	AnOwedReclaimLeavesTheFreeRegionUntilGivenBack();
	return 0;
}
