// A stand-in for SFTK.exe in the import-redirect tests: it imports xlive.dll by ordinal only, as the game does (the
// import library is the decoy's, whose exports have no names). One ordinal is XNetGetEthernetLinkStatus (75: Ember's answers 0x0B, the decoy's 0), one an
// offline ordinal the game imports, XLiveRender (5002: no arguments, so a __cdecl call pops the same; Ember answers 0).
//   SfxtProbeGame.exe <report file>
// The report: the full path of the xlive.dll that loaded, then "same 1" when LoadLibrary("xlive.dll") returns that
// module, "hook 1" when SfxtProbeHook.dll was injected, and "compat 1" when an sfxt_xlive_compat.dll got loaded.
// Exit code: 10 x 75's answer + 5002's answer.
#include <windows.h>

#include <cstdio>
#include <cwchar>

extern "C" __declspec(dllimport) int __cdecl ProbeLink(void);   // ordinal 75
extern "C" __declspec(dllimport) int __cdecl ProbeOffline(void);   // ordinal 5002

int wmain(int argc, wchar_t** argv) {
	const int code = 10 * ProbeLink() + ProbeOffline();
	if (argc < 2) return code;
	wchar_t path[MAX_PATH] = {};
	const HMODULE loaded = GetModuleHandleW(L"xlive.dll");
	GetModuleFileNameW(loaded, path, MAX_PATH);
	FILE* report = _wfopen(argv[1], L"w");
	if (!report) return 100;
	std::fwprintf(report, L"%s\nsame %d\nhook %d\ncompat %d\n", path, LoadLibraryW(L"xlive.dll") == loaded ? 1 : 0,
		GetModuleHandleW(L"SfxtProbeHook.dll") ? 1 : 0, GetModuleHandleW(L"sfxt_xlive_compat.dll") ? 1 : 0);
	std::fclose(report);
	return code;
}
