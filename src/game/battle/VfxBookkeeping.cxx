#include "game/battle/VfxBookkeeping.hxx"

#include <intrin.h>

#include "game/battle/VfxActorSlots.hxx"

namespace sfxt::game {
namespace {

using namespace vfx_container;

// A shared_ptr control block's use count (MSVC 2010 _Ref_count_base: vftable, uses, weaks).
constexpr std::size_t kControlUses = 4;

void AddUses(std::uint32_t control, long delta) {
	_InterlockedExchangeAdd(reinterpret_cast<volatile long*>(static_cast<std::uintptr_t>(control) + kControlUses), delta);
}

// Whether every object a group's ring names is the container's own, with its owner's control block.
bool RingOwned(const VfxContainerView& view, const VfxGroup& group) {
	for (const VfxShared& entry : group.ring) {
		if (!entry.object) continue;
		bool owned = false;
		for (std::size_t i = 0; i < view.Capacity() && !owned; ++i) owned = view.Owner(i) == entry;
		if (!owned) return false;
	}
	return true;
}

// The container's own shared_ptr of `object` (its owner array's entry), or an empty one when it is not the container's.
VfxShared OwnedShared(const VfxContainerView& view, std::uint32_t object) {
	for (std::size_t i = 0; i < view.Capacity(); ++i)
		if (view.Owner(i).object == object) return view.Owner(i);
	return {};
}

// A stack entry written as the game writes one (a shared_ptr assignment): the new object's count up, the replaced
// entry's down. Every object is also held by the owner array, so no count reaches zero.
void SetStackEntry(VfxContainerView& view, std::size_t index, VfxShared entry) {
	const VfxShared old = view.FreeEntry(index);
	if (old == entry) return;
	if (entry.control) AddUses(entry.control, 1);
	if (old.control) AddUses(old.control, -1);
	view.SetFreeEntry(index, entry);
}

} // namespace

VfxBookkeeping::VfxBookkeeping() : ring_(kRollbackWindowFrames) {}

void VfxBookkeeping::Clear() {
	for (Frame& f : ring_) f.saved = false;
}

void VfxBookkeeping::Save(std::uint32_t frame, std::int32_t hi, const BattleSystem& s) {
	Frame& f = ring_[frame % ring_.size()];
	f.frame = frame;
	f.hi = hi;
	f.count = 0;
	f.saved = true;
	s.ForEachObject([&](void* object) {
		if (!s.Is(object, s.Addresses().objects.vfxContainer) || f.count == kMaxContainers) return;
		const VfxContainerView view(object);
		if (!view.StackPlausible()) return;
		Container& c = f.containers[f.count++];
		c.address = view.Address();
		c.nextFree = view.NextFree();
		c.highWater = view.HighWater();
		c.capacity = view.Capacity();
		c.listToggle = view.ListToggle();
		for (std::size_t i = 0; i < c.capacity; ++i) c.free[i] = view.FreeEntry(i).object;
		const int groups = view.GroupCount();
		c.groupCount = groups < 0 || static_cast<std::size_t>(groups) > kMaxGroups ? kMaxGroups + 1 : static_cast<std::size_t>(groups);
		for (std::size_t i = 0; i < c.groupCount && i < kMaxGroups; ++i) c.groups[i] = view.Group(i);
		c.lateCount = c.lateSeen = 0;
		view.ForEachListed([&](void* object) {
			const std::int32_t id = vfx_actor::SpawnId(object);
			if (id <= hi) return;
			++c.lateSeen;
			if (c.lateCount < kMaxLate) c.late[c.lateCount++] = {static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(object)), id};
		});
	});
}

VfxBookkeepingRestore VfxBookkeeping::KeepLateStamped(std::uint32_t frame) {
	VfxBookkeepingRestore result;
	const Frame& f = ring_[frame % ring_.size()];
	if (!f.saved || f.frame != frame) return result;
	for (std::size_t k = 0; k < f.count; ++k) {
		const Container& saved = f.containers[k];
		result.lateLost += static_cast<int>(saved.lateSeen - saved.lateCount);
		if (!saved.lateCount) continue;
		VfxContainerView(reinterpret_cast<void*>(saved.address)).ForEachListed([&](void* object) {
			const auto address = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(object));
			for (std::size_t i = 0; i < saved.lateCount; ++i) {
				if (saved.late[i].object != address || saved.late[i].spawnId != vfx_actor::SpawnId(object)) continue;
				vfx_actor::SetSpawnId(object, f.hi);
				++result.lateKept;
			}
		});
	}
	return result;
}

VfxBookkeepingRestore VfxBookkeeping::Restore(std::uint32_t frame) {
	VfxBookkeepingRestore result;
	const Frame& f = ring_[frame % ring_.size()];
	if (!f.saved || f.frame != frame) return result;
	for (std::size_t k = 0; k < f.count; ++k) {
		const Container& saved = f.containers[k];
		VfxContainerView view(reinterpret_cast<void*>(saved.address));
		if (view.Capacity() != saved.capacity || !view.StackPlausible()) {
			++result.laidOut;
			continue;
		}
		if (!RestoreFreeStack(view, saved)) {
			++result.freeMissing;
			continue;
		}
		view.SetHighWater(saved.highWater);
		view.SetListToggle(saved.listToggle);
		switch (RestoreGroups(view, saved)) {
		case GroupsRestore::Restored: break;
		case GroupsRestore::TooMany: ++result.groupsMany; break;
		case GroupsRestore::NoRoom: ++result.groupsRoom; break;
		case GroupsRestore::Stranger: ++result.groupsStranger; break;
		}
		++result.containers;
	}
	return result;
}

// The saved free region, in its order, each entry the container's own shared_ptr of its object. The entries below it
// are the stack's history (a spawn copies its entry out and leaves it; a give-back overwrites whatever entry is next):
// nothing reads them, so they stay as they are. (Before 2026-12-04 the region was rebuilt by permuting the live
// entries, which assumed every object kept an entry somewhere: a give-back had overwritten some, and two restores of
// 492 left the stack as it was.)
bool VfxBookkeeping::RestoreFreeStack(VfxContainerView& view, const Container& saved) {
	std::array<VfxShared, kMaxCapacity> put{};
	for (std::size_t i = saved.nextFree; i < saved.capacity; ++i) {
		put[i] = OwnedShared(view, saved.free[i]);
		if (!put[i].object) return false;
	}
	for (std::size_t i = saved.nextFree; i < saved.capacity; ++i) SetStackEntry(view, i, put[i]);
	view.SetNextFree(saved.nextFree);
	return true;
}

// The saved records back in place of the live ones: the saved rings' counts up, then the live rings' down (each object
// is held by the container's owner array as well, so none reaches zero), then the records and the vector's end.
VfxBookkeeping::GroupsRestore VfxBookkeeping::RestoreGroups(VfxContainerView& view, const Container& saved) {
	const int live = view.GroupCount();
	if (live < 0 || saved.groupCount > kMaxGroups) return GroupsRestore::TooMany;
	const auto liveCount = static_cast<std::size_t>(live);
	bool same = liveCount == saved.groupCount;
	for (std::size_t i = 0; i < saved.groupCount && same; ++i) same = view.Group(i) == saved.groups[i];
	if (same) return GroupsRestore::Restored;
	if (view.GroupRoom() < static_cast<int>(saved.groupCount)) return GroupsRestore::NoRoom;
	for (std::size_t i = 0; i < saved.groupCount; ++i) {
		if (!RingOwned(view, saved.groups[i])) return GroupsRestore::Stranger;
	}
	for (std::size_t i = 0; i < liveCount; ++i) {
		if (!RingOwned(view, view.Group(i))) return GroupsRestore::Stranger;
	}
	for (std::size_t i = 0; i < saved.groupCount; ++i) {
		for (const VfxShared& entry : saved.groups[i].ring)
			if (entry.object) AddUses(entry.control, 1);
	}
	for (std::size_t i = 0; i < liveCount; ++i) {
		for (const VfxShared& entry : view.Group(i).ring)
			if (entry.object) AddUses(entry.control, -1);
		*view.GroupAt(i) = VfxGroup{};
	}
	for (std::size_t i = 0; i < saved.groupCount; ++i) *view.GroupAt(i) = saved.groups[i];
	view.SetGroupCount(saved.groupCount);
	return GroupsRestore::Restored;
}

// As the game's reclaim gives a slot back: entry[--next free] = the object. An object already in the free region is
// not given back again (the entries below next free are history and say nothing about which slots are taken).
VfxBookkeeping::GiveBackResult VfxBookkeeping::GiveBack(std::uintptr_t container, std::uintptr_t object) {
	VfxContainerView view(reinterpret_cast<void*>(container));
	const std::uint16_t nextFree = view.NextFree();
	if (!view.StackPlausible()) return GiveBackResult::NotPlausible;
	for (std::size_t j = nextFree; j < view.Capacity(); ++j) {
		if (view.FreeEntry(j).object == object) return GiveBackResult::AlreadyFree;
	}
	if (nextFree == 0) return GiveBackResult::NotPlausible; // every slot free, and not this object's
	const VfxShared owned = OwnedShared(view, static_cast<std::uint32_t>(object));
	if (!owned.object) return GiveBackResult::NotOwned;
	const std::uint16_t top = static_cast<std::uint16_t>(nextFree - 1);
	SetStackEntry(view, top, owned);
	view.SetNextFree(top);
	return GiveBackResult::Given;
}

} // namespace sfxt::game
