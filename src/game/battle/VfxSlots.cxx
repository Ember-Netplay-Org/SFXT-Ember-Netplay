#include "game/battle/VfxSlots.hxx"

#include <cstring>

namespace sfxt::game {
namespace {

using namespace vfx_slots;
using Entry = std::uint64_t; // {object, control block}, moved whole

std::uint8_t* At(std::uintptr_t container, std::size_t offset) {
	return reinterpret_cast<std::uint8_t*>(container) + offset;
}

std::uint16_t Word(std::uintptr_t container, std::size_t offset) {
	std::uint16_t w;
	std::memcpy(&w, At(container, offset), sizeof w);
	return w;
}

Entry EntryAt(std::uintptr_t container, std::size_t i) {
	Entry e;
	std::memcpy(&e, At(container, kEntries + i * kEntrySize), sizeof e);
	return e;
}

void SetEntry(std::uintptr_t container, std::size_t i, Entry e) {
	std::memcpy(At(container, kEntries + i * kEntrySize), &e, sizeof e);
}

std::uintptr_t ObjectOf(Entry e) {
	return static_cast<std::uintptr_t>(static_cast<std::uint32_t>(e));
}

// The stack as the game keeps it: a capacity the game's containers have, and a next free index inside it.
bool Plausible(std::uint16_t nextFree, std::uint16_t capacity) {
	return capacity > 0 && capacity <= kMaxCapacity && nextFree <= capacity;
}

} // namespace

VfxSlots::VfxSlots() : ring_(kRollbackWindowFrames) {}

void VfxSlots::Clear() {
	for (Frame& f : ring_) f.saved = false;
}

void VfxSlots::Save(std::uint32_t frame, const BattleSystem& s) {
	Frame& f = ring_[frame % ring_.size()];
	f.frame = frame;
	f.count = 0;
	f.saved = true;
	s.ForEachObject([&](void* object) {
		if (!s.Is(object, s.Addresses().objects.vfxContainer) || f.count == kMaxContainers) return;
		const auto container = reinterpret_cast<std::uintptr_t>(object);
		const std::uint16_t nextFree = Word(container, kNextFree), capacity = Word(container, kCapacity);
		if (!Plausible(nextFree, capacity)) return;
		Container& c = f.containers[f.count++];
		c.address = container;
		c.nextFree = nextFree;
		c.capacity = capacity;
		for (std::size_t i = 0; i < capacity; ++i) c.objects[i] = ObjectOf(EntryAt(container, i));
	});
}

VfxSlotsRestore VfxSlots::Restore(std::uint32_t frame) {
	VfxSlotsRestore result;
	const Frame& f = ring_[frame % ring_.size()];
	if (!f.saved || f.frame != frame) return result;
	for (std::size_t k = 0; k < f.count; ++k) {
		const Container& saved = f.containers[k];
		const std::uintptr_t container = saved.address;
		if (Word(container, kCapacity) != saved.capacity || !Plausible(Word(container, kNextFree), saved.capacity)) {
			++result.unknown;
			continue;
		}
		// The saved free region, in its order, from the live entries (each live entry used once); the rest below it.
		std::array<Entry, kMaxCapacity> live{}, put{};
		std::array<bool, kMaxCapacity> taken{};
		for (std::size_t i = 0; i < saved.capacity; ++i) live[i] = EntryAt(container, i);
		bool found = true;
		for (std::size_t i = saved.nextFree; i < saved.capacity && found; ++i) {
			std::size_t j = 0;
			while (j < saved.capacity && (taken[j] || ObjectOf(live[j]) != saved.objects[i])) ++j;
			found = j < saved.capacity;
			if (found) {
				taken[j] = true;
				put[i] = live[j];
			}
		}
		if (!found) {
			++result.unknown;
			continue;
		}
		std::size_t below = 0;
		for (std::size_t i = 0; i < saved.capacity; ++i) {
			if (!taken[i]) put[below++] = live[i];
		}
		for (std::size_t i = 0; i < saved.capacity; ++i) SetEntry(container, i, put[i]);
		std::memcpy(At(container, kNextFree), &saved.nextFree, sizeof saved.nextFree);
		++result.containers;
	}
	return result;
}

void VfxSlots::GiveBack(std::uintptr_t container, std::uintptr_t object) {
	const std::uint16_t nextFree = Word(container, kNextFree), capacity = Word(container, kCapacity);
	if (!Plausible(nextFree, capacity) || nextFree == 0) return;
	for (std::size_t j = 0; j < nextFree; ++j) {
		if (ObjectOf(EntryAt(container, j)) != object) continue;
		const std::uint16_t top = static_cast<std::uint16_t>(nextFree - 1);
		const Entry e = EntryAt(container, j);
		SetEntry(container, j, EntryAt(container, top));
		SetEntry(container, top, e);
		std::memcpy(At(container, kNextFree), &top, sizeof top);
		return;
	}
}

} // namespace sfxt::game
