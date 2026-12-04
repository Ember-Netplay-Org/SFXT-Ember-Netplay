// VfxBookkeeping (src/game/battle/VfxBookkeeping): a Vfx container laid out as the game's (VfxContainer.hxx). Its free-slot
// stack saved and put back in its order after a restore gave the born-after objects' slots back in list order, an owed
// reclaim given back again, the list toggle and high-water index back, and the group records' rings back with every
// control block's count right.
#include <cstdint>
#include <cstdio>
#include <memory>

#include "FakeBattle.hxx"
#include "game/battle/VfxBookkeeping.hxx"

using namespace sfxt_test;
namespace layout = sfxt::game::vfx_container;

namespace {

constexpr std::uint16_t kCapacity = 8;

std::uint32_t Address(const void* p) {
	return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p));
}

struct Battle {
	FakeVtables image;
	BattleAddresses a;
	FakeSystem system;
	FakeObject<0x8E0> container;
	struct Control {
		std::uint32_t vftable = 0, uses = 2, weaks = 1; // the owner array's reference and the stack entry's
	};
	std::array<Control, kCapacity> controls{};
	std::array<VfxGroup, 24> groups{}; // the group vector's buffer, room for 24

	Battle() {
		a.objects.vfxContainer = image.Add({nullptr});
		container.SetVtable(a.objects.vfxContainer, image);
		system.actors.Set({container.Ptr()});
		container.Set<std::uint16_t>(layout::kCapacity, kCapacity);
		for (std::uint32_t i = 0; i < kCapacity; ++i) {
			const VfxShared owned{Object(i), Address(&controls[i])};
			container.Set<VfxShared>(layout::kObjects + i * sizeof(VfxShared), owned);
			container.Set<VfxShared>(layout::kFreeStack + i * sizeof(VfxShared), owned);
		}
		container.Set<std::uint32_t>(layout::kGroups, Address(groups.data()));
		container.Set<std::uint32_t>(layout::kGroups + 4, Address(groups.data()));
		container.Set<std::uint32_t>(layout::kGroups + 8, Address(groups.data() + groups.size()));
	}
	static std::uint32_t Object(std::uint32_t i) { return 0x1000 + 0x100 * i; }
	VfxShared Shared(std::uint32_t i) { return {Object(i), Address(&controls[i])}; }
	VfxContainerView View() { return VfxContainerView(container.Ptr()); }
	BattleSystem System() { return system.View(a, image); }
	// The game's spawn and give-back.
	std::uint32_t Spawn() {
		const std::uint16_t i = View().NextFree();
		View().SetNextFree(i + 1);
		return View().FreeEntry(i).object;
	}
	// The game's give-back: entry[--next free] = the object's shared_ptr (an assignment: counts moved).
	void Give(std::uint32_t object) {
		const std::uint16_t i = View().NextFree() - 1;
		View().SetNextFree(i);
		const VfxShared old = View().FreeEntry(i);
		--controls[(old.object - 0x1000) / 0x100].uses;
		++controls[(object - 0x1000) / 0x100].uses;
		View().SetFreeEntry(i, Shared((object - 0x1000) / 0x100));
	}
	// Every stack entry keeps its own object's control block.
	bool PairsWhole() {
		for (std::size_t i = 0; i < kCapacity; ++i) {
			const VfxShared e = View().FreeEntry(i);
			if (e.control != Address(&controls[(e.object - 0x1000) / 0x100])) return false;
		}
		return true;
	}
	// The game's listing into a group: a new record, or the next ring entry of record `at` (a shared_ptr copy).
	void Group(std::size_t at, std::uint32_t key, std::uint32_t object) {
		VfxContainerView view = View();
		if (at == static_cast<std::size_t>(view.GroupCount())) {
			view.SetGroupCount(at + 1);
			*view.GroupAt(at) = VfxGroup{key};
		}
		VfxGroup& g = *view.GroupAt(at);
		const std::uint32_t index = (object - 0x1000) / 0x100;
		if (g.ring[g.next].object) --controls[(g.ring[g.next].object - 0x1000) / 0x100].uses;
		g.ring[g.next] = Shared(index);
		++controls[index].uses;
		++g.count;
		g.next = (g.next + 1) % layout::kGroupRing;
	}
	// The reclaim erasing an empty record (its ring's references released).
	void Erase(std::size_t at) {
		VfxContainerView view = View();
		for (const VfxShared& e : view.GroupAt(at)->ring)
			if (e.object) --controls[(e.object - 0x1000) / 0x100].uses;
		const std::size_t count = static_cast<std::size_t>(view.GroupCount());
		for (std::size_t i = at; i + 1 < count; ++i) *view.GroupAt(i) = *view.GroupAt(i + 1);
		*view.GroupAt(count - 1) = VfxGroup{};
		view.SetGroupCount(count - 1);
	}
	// Each control's count is its owner's plus the stack and ring entries naming it.
	bool CountsRight() {
		std::array<std::uint32_t, kCapacity> expected;
		expected.fill(1);
		VfxContainerView view = View();
		for (std::size_t i = 0; i < kCapacity; ++i) ++expected[(view.FreeEntry(i).object - 0x1000) / 0x100];
		for (int g = 0; g < view.GroupCount(); ++g)
			for (const VfxShared& e : view.GroupAt(static_cast<std::size_t>(g))->ring)
				if (e.object) ++expected[(e.object - 0x1000) / 0x100];
		for (std::size_t i = 0; i < kCapacity; ++i)
			if (controls[i].uses != expected[i]) return false;
		return true;
	}
};

// Two objects spawned in one update; the restore gives them back in list (spawn) order, reversed on the stack.
void ARestorePutsTheFreeOrderBack() {
	auto b = std::make_unique<Battle>();
	VfxBookkeeping books;
	b->Spawn();
	books.Save(10, 0, b->System());
	const std::uint32_t first = b->Spawn(), second = b->Spawn();
	b->Give(first); // the container's restore, in list order
	b->Give(second);
	CHECK_EQ(b->View().FreeEntry(b->View().NextFree()).object, second); // the replay would take the other slot first
	const VfxBookkeepingRestore r = books.Restore(10);
	CHECK_EQ(r.containers, 1);
	CHECK_EQ(r.Unknown(), 0);
	CHECK_EQ(b->View().NextFree(), 1);
	CHECK_EQ(b->Spawn(), first);
	CHECK_EQ(b->Spawn(), second);
	CHECK(b->PairsWhole());
	CHECK(b->CountsRight());
}

// An object reclaimed after the saved frame leaves the free region at the restore and is given back by the replay.
void AnOwedReclaimLeavesTheFreeRegionUntilGivenBack() {
	auto b = std::make_unique<Battle>();
	VfxBookkeeping books;
	const std::uint32_t held = b->Spawn();
	books.Save(20, 0, b->System());
	b->Give(held); // the first play's reclaim in the update of 21
	CHECK_EQ(books.Restore(20).containers, 1);
	CHECK_EQ(b->View().NextFree(), 1); // as saved: the held object's slot is not free
	CHECK(b->View().FreeEntry(b->View().NextFree()).object != held);
	CHECK(books.GiveBack(b->View().Address(), held) == VfxBookkeeping::GiveBackResult::Given); // the replay of the reclaim
	CHECK_EQ(b->View().NextFree(), 0);
	CHECK_EQ(b->View().FreeEntry(0).object, held);
	CHECK(b->PairsWhole());
	CHECK(b->CountsRight());
	CHECK(books.GiveBack(b->View().Address(), held) == VfxBookkeeping::GiveBackResult::AlreadyFree); // free already: never given back twice
	CHECK_EQ(b->View().NextFree(), 0);
	CHECK_EQ(books.Restore(99).containers, 0); // never saved
}

// The list a listing joins flips per listing; the high-water index only grows: both as saved.
void TheListToggleAndHighWaterComeBack() {
	auto b = std::make_unique<Battle>();
	VfxBookkeeping books;
	b->View().SetListToggle(1);
	b->View().SetHighWater(3);
	books.Save(30, 0, b->System());
	b->View().SetListToggle(0);
	b->View().SetHighWater(5);
	CHECK_EQ(books.Restore(30).Unknown(), 0);
	CHECK_EQ(b->View().ListToggle(), 1);
	CHECK_EQ(b->View().HighWater(), 3);
}

// A ring that took a new object after the frame, and a record erased after it, come back as saved; every control's
// count follows the references the records hold.
void TheGroupRecordsComeBackWithTheirCounts() {
	auto b = std::make_unique<Battle>();
	VfxBookkeeping books;
	b->Group(0, 0xA, Battle::Object(1));
	b->Group(1, 0xB, Battle::Object(2));
	books.Save(40, 0, b->System());
	b->Group(0, 0xA, Battle::Object(3)); // after the frame: the ring takes another
	b->Erase(1);                          // and the other record empties
	b->Group(1, 0xC, Battle::Object(4)); // a new group in its place
	CHECK(b->CountsRight());
	const VfxBookkeepingRestore r = books.Restore(40);
	CHECK_EQ(r.Unknown(), 0);
	VfxContainerView view = b->View();
	CHECK_EQ(view.GroupCount(), 2);
	CHECK_EQ(view.Group(0).key, 0xAu);
	CHECK_EQ(view.Group(0).count, 1);
	CHECK_EQ(view.Group(0).next, 1u);
	CHECK_EQ(view.Group(0).ring[0].object, Battle::Object(1));
	CHECK_EQ(view.Group(0).ring[1].object, 0u);
	CHECK_EQ(view.Group(1).key, 0xBu);
	CHECK_EQ(view.Group(1).ring[0].object, Battle::Object(2));
	CHECK(b->CountsRight());
}

// More group records than 16 (a supers-heavy moment on MSR/0 met more: the restore left them as they were and the
// replay's listing found a ring full the first play had not) all come back.
void ManyGroupRecordsComeBack() {
	auto b = std::make_unique<Battle>();
	VfxBookkeeping books;
	constexpr std::size_t kRecords = 20;
	for (std::size_t i = 0; i < kRecords; ++i) b->Group(i, 0x100 + static_cast<std::uint32_t>(i), Battle::Object(i % kCapacity));
	books.Save(60, 0, b->System());
	for (std::size_t i = 0; i < kRecords; ++i) b->Group(i, 0, Battle::Object((i + 1) % kCapacity)); // each ring takes another
	const VfxBookkeepingRestore r = books.Restore(60);
	CHECK_EQ(r.Unknown(), 0);
	VfxContainerView view = b->View();
	CHECK_EQ(view.GroupCount(), static_cast<int>(kRecords));
	for (std::size_t i = 0; i < kRecords; ++i) {
		CHECK_EQ(view.Group(i).count, 1);
		CHECK_EQ(view.Group(i).ring[1].object, 0u);
	}
	CHECK(b->CountsRight());
}

// A record naming an object the container does not own is left alone (no count is moved).
void AGroupNamingAStrangerIsLeftAlone() {
	auto b = std::make_unique<Battle>();
	VfxBookkeeping books;
	books.Save(50, 0, b->System());
	b->Group(0, 0xA, Battle::Object(1));
	b->View().GroupAt(0)->ring[1] = VfxShared{0xDEAD000, 0}; // not one of the container's
	CHECK_EQ(books.Restore(50).groupsStranger, 1);
	CHECK_EQ(b->View().GroupCount(), 1);
}

// Slots given back out of spawn order overwrite the stack's history below next free: an object taken may no longer be
// named there, and a free one is named twice. The restore and the replay's give-back still work (before 2026-12-04 they
// searched the history: the restore gave up, and a give-back could find a free object's old entry and give it again).
void TheStackHistoryNeedNotNameTheTakenSlots() {
	auto b = std::make_unique<Battle>();
	VfxBookkeeping books;
	const std::uint32_t a = b->Spawn(), c = b->Spawn(), d = b->Spawn(); // entries 0..2
	b->Give(a); // entry 2 := a: d (taken) is no longer named below next free, a is named twice
	CHECK_EQ(b->View().NextFree(), 2);
	books.Save(60, 0, b->System()); // free: a, then 3..7
	b->Give(d); // the first play's reclaim of d in the update of 60: entry 1 := d, c (taken) unnamed
	b->Give(c); // and of c: entry 0 := c
	const VfxBookkeepingRestore r = books.Restore(60);
	CHECK_EQ(r.Unknown(), 0);
	CHECK_EQ(b->View().NextFree(), 2);
	CHECK_EQ(b->View().FreeEntry(2).object, a);
	CHECK(b->CountsRight());
	CHECK(books.GiveBack(b->View().Address(), d) == VfxBookkeeping::GiveBackResult::Given); // the replay's owed kills, in the first play's order
	CHECK(books.GiveBack(b->View().Address(), c) == VfxBookkeeping::GiveBackResult::Given);
	CHECK_EQ(b->View().NextFree(), 0);
	CHECK_EQ(b->View().FreeEntry(0).object, c);
	CHECK_EQ(b->View().FreeEntry(1).object, d);
	CHECK(books.GiveBack(b->View().Address(), a) == VfxBookkeeping::GiveBackResult::AlreadyFree); // a is free: its old entries say nothing
	CHECK(b->CountsRight());
	CHECK(b->PairsWhole());
}

} // namespace

int main() {
	ARestorePutsTheFreeOrderBack();
	AnOwedReclaimLeavesTheFreeRegionUntilGivenBack();
	TheListToggleAndHighWaterComeBack();
	TheGroupRecordsComeBackWithTheirCounts();
	ManyGroupRecordsComeBack();
	AGroupNamingAStrangerIsLeftAlone();
	TheStackHistoryNeedNotNameTheTakenSlots();
	return 0;
}
