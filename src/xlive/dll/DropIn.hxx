// Drop-in start (package DROPIN, docs/guides/PORTABLE.md): SFTK.exe started by itself brings SFxT Ember up, as
// XLiveLessNess did, when ember.ini sits beside this xlive.dll (DropInCore.hxx has the file's keys).
//
// Arm runs in DllMain (the loader lock: no LoadLibrary, no thread, no file but GetFileAttributes) and only when
//   - ember.ini is beside this DLL,
//   - the process's exe imports xlive.dll (so this is the process's start: a static import, before the exe's entry
//     point; a test that reads only the image, the same on Windows and under Wine, where DllMain's lpReserved was not
//     checked),
//   - the launcher did not start it (SFXT_LAUNCHED, BUILD_PLAN I11) and no sidecar is loaded.
// It then writes a JMP to the stub over the first 5 bytes of the exe's entry point, keeping the originals. Patching the
// code, not the header's AddressOfEntryPoint: Windows takes the start address for the first thread from the image when
// the process is created (before any DLL is loaded), and Wine has taken it from the header or from the image's section
// information depending on its version, so a header change is ignored or not; the code at that address is what every
// one of them runs.
//
// The stub runs on the main thread once every DLL's DllMain has returned, before any game code (the CRT's start
// included). It puts the 5 bytes back, reads ember.ini, applies the launcher's environment (sfxt.env, data dir, fast
// boot, PATH; DropInCore.hxx PlanEnvironment), checks that SfxtSidecar.dll in the Ember folder is this xlive.dll's
// version and loads it with LoadLibraryExW(LOAD_WITH_ALTERED_SEARCH_PATH), then jumps to the original entry point with
// the stack as the loader left it. On any failure the game starts on Ember's plain xlive.dll (no sidecar), with what
// went wrong in xlive.log; nothing is shown.
#pragma once

#include "Log.hxx"

#include <windows.h>

namespace xlive::dropin {

// From DllMain(DLL_PROCESS_ATTACH).
void Arm(HMODULE self);

// The stub's lines (and Arm's decision), into the log XLiveInitializeEx opened: the stub runs before there is one.
void FlushTo(Log& log);

} // namespace xlive::dropin
