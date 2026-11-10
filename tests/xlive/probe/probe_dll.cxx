// The other modules of the import-redirect and xlive.dll tests, one source built three ways (tests/xlive/dll.cmake):
//   SfxtProbeXlive: the decoy xlive.dll in the probe's folder (the "game folder's own"): version 0, ordinal 5331 = 7.
//   SfxtProbeCompat: a stand-in sfxt_xlive_compat.dll: ordinal 5331 = 3, and XCloseHandle/XEnumerate (5251/5256) that
//     answer the handles Ember's xlive.dll routes to them.
//   SfxtProbeHook: a DLL for Detours to inject, as the launcher injects the sidecar.
// Each .def maps the names below to its ordinals; ordinal 1 is the export Detours requires of an injected DLL.
#include <windows.h>

extern "C" {

int __cdecl ProbeDecoyVersion(void) { return 0; }
int __cdecl ProbeDecoyForwarded(void) { return 7; }
int __cdecl ProbeCompatForwarded(void) { return 3; }
void __cdecl ProbeInjected(void) {}

// The compat stub's answers for foreign handles: recognisable values the xlive.dll test checks.
BOOL __stdcall ProbeCompatCloseHandle(HANDLE h) { return h == reinterpret_cast<HANDLE>(0x1234) ? TRUE : FALSE; }
DWORD __stdcall ProbeCompatEnumerate(HANDLE, void*, DWORD, DWORD* items, void*) {
	if (items) *items = 5;
	return 0x5256;
}

} // extern "C"

BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }