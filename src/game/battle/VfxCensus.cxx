#include "game/battle/VfxCensus.hxx"

#include <algorithm>

namespace sfxt::game {
namespace {

constexpr int kSpawnIdSlot = 13; // Vfx::Impl::Actor slot 13: the spawn id

} // namespace

std::int32_t VfxSpawnId(void* object) {
	using Getter = std::int32_t(__thiscall*)(void*);
	return reinterpret_cast<Getter>((*static_cast<void***>(object))[kSpawnIdSlot])(object);
}

VfxCensus CountVfx(const BattleSystem& s, std::int32_t hi) {
	VfxCensus c;
	s.ForEachObject([&](void* object) {
		if (!s.Is(object, s.Addresses().objects.vfxContainer)) return;
		++c.containers;
		const VfxContainerView container(object);
		c.readable = container.ForEachListed([&](void* listed) {
			++c.listed;
			const std::uintptr_t vtable = BattleSystem::VtableOf(listed);
			const auto end = c.classes.begin() + static_cast<std::ptrdiff_t>(c.classCount);
			if (std::find(c.classes.begin(), end, vtable) == end && c.classCount < c.classes.size()) c.classes[c.classCount++] = vtable;
			c.above += VfxSpawnId(listed) > hi ? 1 : 0;
		}) && c.readable;
		c.pending += std::max(container.PendingCount(), 0);
	});
	return c;
}

VfxStackAccount AccountStack(const VfxContainerView& container) {
	VfxStackAccount a;
	a.capacity = container.Capacity();
	a.nextFree = static_cast<std::int16_t>(container.NextFree());
	a.pending = container.PendingCount();
	if (!container.StackPlausible()) return a;
	std::array<std::uint32_t, vfx_container::kMaxCapacity> free{};
	for (int i = a.nextFree; i < a.capacity; ++i) {
		const std::uint32_t object = container.FreeEntry(static_cast<std::size_t>(i)).object;
		const auto end = free.begin() + a.free;
		if (std::find(free.begin(), end, object) != end) ++a.duplicateFree;
		free[static_cast<std::size_t>(a.free++)] = object;
	}
	a.readable = container.ForEachListed([&](void* listed) {
		++a.listed;
		const auto object = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(listed));
		if (std::find(free.begin(), free.begin() + a.free, object) != free.begin() + a.free) ++a.listedFree;
	});
	return a;
}

} // namespace sfxt::game
