#pragma once

// Bytes written over this process's code, or over a pointer the code jumps through (a vftable slot, a jump table's
// entry): the page made writable for the write and its protection put back, the instruction cache flushed. The one
// routine every change to the game's code goes through: CodePatch, HookSet's slots, the LIVE Battle item's entry, the
// sidecar's boot patches (PatchCode, Instance, FastBoot, the guests) and the drop-in start of Ember's xlive.dll.
//
// Header-only, Windows only, no logging: xlive.dll and the launcher compile it in too (they link no sidecar code, BUILD_PLAN
// D24), and each caller says what a failure means.

#include <windows.h>

#include <cstddef>
#include <cstring>

namespace sfxt::game {

// Writes `size` bytes from `bytes` at `at`. False, with nothing written, when the page cannot be made writable.
inline bool WriteCode(void* at, const void* bytes, std::size_t size)
{
	DWORD protect = 0;
	if (!VirtualProtect(at, size, PAGE_EXECUTE_READWRITE, &protect)) return false;
	std::memcpy(at, bytes, size);
	VirtualProtect(at, size, protect, &protect);
	FlushInstructionCache(GetCurrentProcess(), at, size);
	return true;
}

} // namespace sfxt::game
