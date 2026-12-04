#include "game/battle/VfxBookkeeping.hxx"

#include <intrin.h>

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

} // namespace

VfxBookkeeping::VfxBookkeeping() : ring_(kRollbackWindowFrames) {}

void VfxBookkeeping::Clear() {
	for (Frame& f : ring_) f.saved = false;
}

void VfxBookkeeping::Save(std::uint32_t frame, const BattleSystem& s) {
	Frame& f = ring_[frame % ring_.size()];
	f.frame = frame;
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
	});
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
		if (!RestoreGroups(view, saved)) ++result.groups;
		++result.containers;
	}
	return result;
}

// The saved free region, in its order, from the live entries (each live entry used once); the rest below it.
bool VfxBookkeeping::RestoreFreeStack(VfxContainerView& view, const Container& saved) {
	std::array<VfxShared, kMaxCapacity> live{}, put{};
	std::array<bool, kMaxCapacity> taken{};
	for (std::size_t i = 0; i < saved.capacity; ++i) live[i] = view.FreeEntry(i);
	for (std::size_t i = saved.nextFree; i < saved.capacity; ++i) {
		std::size_t j = 0;
		while (j < saved.capacity && (taken[j] || live[j].object != saved.free[i])) ++j;
		if (j == saved.capacity) return false;
		taken[j] = true;
		put[i] = live[j];
	}
	std::size_t below = 0;
	for (std::size_t i = 0; i < saved.capacity; ++i) {
		if (!taken[i]) put[below++] = live[i];
	}
	for (std::size_t i = 0; i < saved.capacity; ++i) view.SetFreeEntry(i, put[i]);
	view.SetNextFree(saved.nextFree);
	return true;
}

// The saved records back in place of the live ones: the saved rings' counts up, then the live rings' down (each object
// is held by the container's owner array as well, so none reaches zero), then the records and the vector's end.
bool VfxBookkeeping::RestoreGroups(VfxContainerView& view, const Container& saved) {
	const int live = view.GroupCount();
	if (live < 0 || saved.groupCount > kMaxGroups) return false;
	const auto liveCount = static_cast<std::size_t>(live);
	bool same = liveCount == saved.groupCount;
	for (std::size_t i = 0; i < saved.groupCount && same; ++i) same = view.Group(i) == saved.groups[i];
	if (same) return true;
	if (view.GroupRoom() < static_cast<int>(saved.groupCount)) return false;
	for (std::size_t i = 0; i < saved.groupCount; ++i) {
		if (!RingOwned(view, saved.groups[i])) return false;
	}
	for (std::size_t i = 0; i < liveCount; ++i) {
		if (!RingOwned(view, view.Group(i))) return false;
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
	return true;
}

void VfxBookkeeping::GiveBack(std::uintptr_t container, std::uintptr_t object) {
	VfxContainerView view(reinterpret_cast<void*>(container));
	const std::uint16_t nextFree = view.NextFree();
	if (!view.StackPlausible() || nextFree == 0) return;
	for (std::size_t j = 0; j < nextFree; ++j) {
		const VfxShared entry = view.FreeEntry(j);
		if (entry.object != object) continue;
		const std::uint16_t top = static_cast<std::uint16_t>(nextFree - 1);
		view.SetFreeEntry(j, view.FreeEntry(top));
		view.SetFreeEntry(top, entry);
		view.SetNextFree(top);
		return;
	}
}

} // namespace sfxt::game
