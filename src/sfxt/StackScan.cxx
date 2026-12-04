// A thread's stack, scanned (StackScan.hxx).
#include "StackScan.hxx"

#include <windows.h>

#include <algorithm>

#include "game/ModulePlace.hxx"

namespace sfxt::stack {

int Words(std::uintptr_t esp, const std::uint32_t*& words) {
	words = reinterpret_cast<const std::uint32_t*>(esp);
	MEMORY_BASIC_INFORMATION region{};
	if (!esp || !VirtualQuery(words, &region, sizeof region) || region.State != MEM_COMMIT) return 0;
	const auto* end = reinterpret_cast<const std::uint32_t*>(static_cast<const BYTE*>(region.BaseAddress) + region.RegionSize);
	return static_cast<int>(std::min<std::ptrdiff_t>(kWords, end - words));
}

bool IsCode(std::uintptr_t address) {
	MEMORY_BASIC_INFORMATION region{};
	return VirtualQuery(reinterpret_cast<void*>(address), &region, sizeof region) && region.State == MEM_COMMIT &&
	       (region.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}

void Name(std::uintptr_t address, char* out, std::size_t size) {
	game::Where(address, out, size);
}

} // namespace sfxt::stack
