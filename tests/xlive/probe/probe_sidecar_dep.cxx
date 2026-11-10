// SfxtProbeSidecarDep.dll: the stand-in sidecars' own import (probe_sidecar.cxx), found only in their folder. Built a
// second time as the install test's stand-in XLiveLessNess xlive.dll (SfxtProbeXlln), whose version resource says
// XLiveLessNess as the real one's does.
#include <windows.h>

extern "C" __declspec(dllexport) int __cdecl ProbeSidecarDep(void) { return 1; }

BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
