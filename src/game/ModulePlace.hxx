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
// The game's folder: the running SFTK.exe's own. The one owner of the game folder in the game's process: every reader of
// the game's files (the patch overlay's index, the game data's fingerprint, the guests, the picker's art) takes it from
// here, never from Steam or the registry; which copy runs is the launcher's choice (src/sfxt/GameChoice.hxx).
std::wstring GameFolder();
// The folder of the module that holds this code (the sidecar).
std::wstring SidecarFolder();

} // namespace sfxt::game
