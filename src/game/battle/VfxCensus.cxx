#include "game/battle/VfxCensus.hxx"

#include <algorithm>

namespace sfxt::game {
namespace {

// Vfx::Impl::Container's two live lists: 12 bytes each, {head node, size, ...} (Container slot 14, S 0x87B720, walks
// them from this + 543 dwords, decrements the size at +4); a node is {next, prev, shared_ptr {object, count}}.
// (The first version read the head at +4: on Windows the first census walked garbage and crashed, 2026-12-03.)
constexpr std::size_t kLiveLists[] = {0x87C, 0x888};
constexpr std::size_t kListHead = 0, kListSize = 4, kNodeNext = 0, kNodePrev = 4, kNodeObject = 8;
constexpr std::uint32_t kMostListed = 1024; // a container holds at most 128; more is not a list
constexpr int kSpawnIdSlot = 13;
// The pending vector of shared_ptr<Object> (8 bytes each) at +0x86C {first, last}, which slot 17 (S 0x87D590) empties
// into the live lists (or kills, for an object already dead), and slot 7's restore clears.
constexpr std::size_t kPending = 0x86C, kPendingEntry = 8;              // Vfx::Impl::Actor slot 13: the spawn id

template <class T> T At(const void* base, std::size_t offset) {
	return *reinterpret_cast<const T*>(static_cast<const std::uint8_t*>(base) + offset);
}

std::int32_t SpawnId(void* object) {
	using Getter = std::int32_t(__thiscall*)(void*);
	return reinterpret_cast<Getter>((*static_cast<void***>(object))[kSpawnIdSlot])(object);
}

// One list's objects counted, those above `hi` too. False when it does not walk as a list.
bool CountList(const void* list, std::int32_t hi, VfxCensus& c) {
	const auto* head = At<const std::uint8_t*>(list, kListHead);
	const std::uint32_t size = At<std::uint32_t>(list, kListSize);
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
		for (const std::size_t list : kLiveLists) c.readable = CountList(static_cast<std::uint8_t*>(object) + list, hi, c) && c.readable;
		const auto first = At<std::uintptr_t>(object, kPending), last = At<std::uintptr_t>(object, kPending + 4);
		if (last >= first && last - first <= kMostListed * kPendingEntry) c.pending += static_cast<int>((last - first) / kPendingEntry);
	});
	return c;
}

} // namespace sfxt::game
