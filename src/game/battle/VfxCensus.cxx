#include "game/battle/VfxCensus.hxx"

#include <algorithm>

#include "game/battle/VfxContainer.hxx"

namespace sfxt::game {
namespace {

// A list node {next, prev, shared_ptr {object, count}} (VfxContainer.hxx). (The first version read a list's head at +4:
// on Windows the first census walked garbage and crashed, 2026-12-03.)
constexpr std::size_t kNodeNext = 0, kNodePrev = 4, kNodeObject = 8;
constexpr std::uint32_t kMostListed = 1024; // a container holds at most 128; more is not a list
constexpr int kSpawnIdSlot = 13;            // Vfx::Impl::Actor slot 13: the spawn id

template <class T> T At(const void* base, std::size_t offset) {
	return *reinterpret_cast<const T*>(static_cast<const std::uint8_t*>(base) + offset);
}

std::int32_t SpawnId(void* object) {
	using Getter = std::int32_t(__thiscall*)(void*);
	return reinterpret_cast<Getter>((*static_cast<void***>(object))[kSpawnIdSlot])(object);
}

// One list's objects counted, those above `hi` too. False when it does not walk as a list.
bool CountList(const VfxContainerView& container, std::size_t list, std::int32_t hi, VfxCensus& c) {
	const std::uint8_t* head = container.ListHead(list);
	const std::uint32_t size = container.ListSize(list);
	if (!head || size > kMostListed) return false;
	std::uint32_t walked = 0;
	for (const std::uint8_t* node = At<const std::uint8_t*>(head, kNodeNext); node != head; node = At<const std::uint8_t*>(node, kNodeNext)) {
		if (!node || walked > size || At<const std::uint8_t*>(At<const std::uint8_t*>(node, kNodeNext), kNodePrev) != node) return false;
		if (void* object = At<void*>(node, kNodeObject)) {
			++c.listed;
			const std::uintptr_t vtable = BattleSystem::VtableOf(object);
			const auto end = c.classes.begin() + static_cast<std::ptrdiff_t>(c.classCount);
			if (std::find(c.classes.begin(), end, vtable) == end && c.classCount < c.classes.size()) c.classes[c.classCount++] = vtable;
			c.above += SpawnId(object) > hi ? 1 : 0;
		}
		++walked;
	}
	return walked == size;
}

} // namespace

VfxCensus CountVfx(const BattleSystem& s, std::int32_t hi) {
	VfxCensus c;
	s.ForEachObject([&](void* object) {
		if (!s.Is(object, s.Addresses().objects.vfxContainer)) return;
		++c.containers;
		const VfxContainerView container(object);
		for (std::size_t list = 0; list < vfx_container::kLiveLists; ++list) c.readable = CountList(container, list, hi, c) && c.readable;
		c.pending += std::max(container.PendingCount(), 0);
	});
	return c;
}

} // namespace sfxt::game
