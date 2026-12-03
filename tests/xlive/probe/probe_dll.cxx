// The other modules of the import-redirect and xlive.dll tests, one source built three ways (tests/xlive/dll.cmake):
//   SfxtProbeXlive: the decoy xlive.dll in the probe's folder (the "game folder's own"): ordinal 75 = 0, ordinal 5002 = 7.
//   SfxtProbeCompat: a stray sfxt_xlive_compat.dll left in the game folder: ordinal 5002 = 3. Ember's xlive.dll answers
//     every ordinal itself (BUILD_PLAN D23), so nothing may load it.
//   SfxtProbeHook: a DLL for Detours to inject, as the launcher injects the sidecar.
// Each .def maps the names below to its ordinals; ordinal 1 is the export Detours requires of an injected DLL.
#include <windows.h>

extern "C" {

int __cdecl ProbeDecoyLink(void) { return 0; }
int __cdecl ProbeDecoyOffline(void) { return 7; }
int __cdecl ProbeCompatOffline(void) { return 3; }
void __cdecl ProbeInjected(void) {}

} // extern "C"

BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
