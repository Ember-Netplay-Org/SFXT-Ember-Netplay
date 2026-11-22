// A few bytes of game code changed in place, only while they are still the bytes the change was made for.
#pragma once
#include <windows.h>

#include <cstddef>
#include <cstring>

namespace sfxt {

// Writes `to` over the code at `at` when it holds `from`. False when it does not (another build, or already changed by
// something else) or the page cannot be made writable.
template <size_t N> bool PatchCode(void* at, const BYTE (&from)[N], const BYTE (&to)[N]) {
	if (memcmp(at, from, N)) return false;
	DWORD protect;
	if (!VirtualProtect(at, N, PAGE_EXECUTE_READWRITE, &protect)) return false;
	memcpy(at, to, N);
	VirtualProtect(at, N, protect, &protect);
	FlushInstructionCache(GetCurrentProcess(), at, N);
	return true;
}

} // namespace sfxt
