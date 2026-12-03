#include "SavePool.hxx"

#include <cstdint>

namespace sfxt::netplay {

SavePool::SavePool()
{
	for (int i = 0; i < kSlots; ++i) slots_[i].index = i;
}

SaveSlot* SavePool::Acquire(int frame)
{
	for (SaveSlot& slot : slots_) {
		if (slot.used) continue;
		slot.used = true;
		slot.frame = frame;
		return &slot;
	}
	return nullptr;
}

SavePool::Buffer SavePool::Classify(const void* buffer) const
{
	if (buffer == &inert_) return Buffer::Inert;
	const int i = IndexOf(buffer);
	if (i < 0) return Buffer::Foreign;
	return slots_[i].used ? Buffer::Held : Buffer::Free;
}

const SaveSlot* SavePool::Held(const void* buffer) const
{
	const int i = IndexOf(buffer);
	return i >= 0 && slots_[i].used ? &slots_[i] : nullptr;
}

SavePool::Buffer SavePool::Release(const void* buffer)
{
	const Buffer kind = Classify(buffer);
	if (kind == Buffer::Held) slots_[IndexOf(buffer)].used = false;
	return kind;
}

void SavePool::ReleaseAll()
{
	for (SaveSlot& slot : slots_) slot.used = false;
}

int SavePool::InUse() const
{
	int used = 0;
	for (const SaveSlot& slot : slots_) used += slot.used ? 1 : 0;
	return used;
}

int SavePool::IndexOf(const void* buffer) const
{
	const auto address = reinterpret_cast<std::uintptr_t>(buffer);
	const auto first = reinterpret_cast<std::uintptr_t>(slots_.data());
	if (address < first || address >= first + sizeof(slots_)) return -1;
	const std::uintptr_t offset = address - first;
	return offset % sizeof(SaveSlot) == 0 ? static_cast<int>(offset / sizeof(SaveSlot)) : -1;
}

} // namespace sfxt::netplay
