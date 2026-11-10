// Loading Ember's xlive.dll into the game without touching the game folder (docs/design/SFXT_ONLINE.md, "Loading
// Ember's xlive.dll"): the launcher creates SFTK.exe suspended, points the name of its xlive.dll import descriptor at
// the full path of Ember's xlive.dll, and resumes it. The loader then binds the game's ordinals to Ember's DLL, and
// every later LoadLibrary("xlive.dll") gets the module already loaded. The game folder's own xlive.dll never loads.
#pragma once

#include <windows.h>

#include <string>

namespace sfxt::launcher {

// For a 32-bit child created suspended, before its loader has run (CreateProcess or DetourCreateProcessWithDlls with
// CREATE_SUSPENDED). Rewrites every import descriptor whose name is `module` (any case) to `path`. False with a
// reason when the exe has no such import or the child's memory cannot be read or written; the caller then ends the
// child rather than run it half redirected.
bool RedirectImport(HANDLE process, const char* module, const std::wstring& path, std::wstring& error);

} // namespace sfxt::launcher
