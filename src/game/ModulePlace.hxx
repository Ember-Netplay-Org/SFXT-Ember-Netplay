#pragma once

// Where code and files are in the process: the module an address is in, as "module+offset" for a log line, and the folder
// a module was loaded from (the game's exe, or the module that holds this code: the sidecar). Includes: Windows.

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace sfxt::game {

// "SFTK.exe+1a2b3c" for an address; "?+<address>" outside every module.
void Where(std::uintptr_t address, char* out, std::size_t size);

// The folder of `module` (null: the game's exe), without a trailing backslash.
std::wstring FolderOf(HMODULE module);
// The folder of the module that holds this code (the sidecar).
std::wstring SidecarFolder();

} // namespace sfxt::game
