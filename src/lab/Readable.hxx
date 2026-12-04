#pragma once

// lab/Readable: how much of a range lies in committed, readable pages (VirtualQuery). For lab checks only: a query per
// page costs far too much for any per-frame path a player runs. Includes: Windows.

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace sfxt::lab {

// How many of `size` bytes from `at` lie in committed, readable pages, counted from `at` (0 when the first does not).
inline std::size_t Readable(const void* at, std::size_t size) {
	const auto begin = reinterpret_cast<std::uintptr_t>(at);
	std::size_t ok = 0;
	while (ok < size) {
		MEMORY_BASIC_INFORMATION m;
		if (!VirtualQuery(reinterpret_cast<const void*>(begin + ok), &m, sizeof m) || m.State != MEM_COMMIT ||
		    (m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) || !m.Protect) {
			break;
		}
		ok = reinterpret_cast<std::uintptr_t>(m.BaseAddress) + m.RegionSize - begin;
	}
	return std::min(ok, size);
}

} // namespace sfxt::lab
