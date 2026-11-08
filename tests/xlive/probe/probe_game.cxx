// A stand-in for SFTK.exe in the import-redirect tests: it imports xlive.dll by ordinal only, as the game does (the
// import library is the decoy's, whose exports have no names). One ordinal is Ember's own (EmberNet_Version, 6001),
// one is an F row (5331) that Ember's xlive.dll forwards to sfxt_xlive_compat.dll.
//   SfxtProbeGame.exe <report file>
// The report: the full path of the xlive.dll that loaded, then "same 1" when LoadLibrary("xlive.dll") returns that
// module, then "hook 1" when SfxtProbeHook.dll was injected. Exit code: 10 x EmberNet_Version() + 5331's answer.
#include <windows.h>

#include <cstdio>
#include <cwchar>

extern "C" __declspec(dllimport) int __cdecl ProbeVersion(void);    // ordinal 6001
extern "C" __declspec(dllimport) int __cdecl ProbeForwarded(void);  // ordinal 5331

int wmain(int argc, wchar_t** argv) {
	const int code = 10 * ProbeVersion() + ProbeForwarded();
	if (argc < 2) return code;
	wchar_t path[MAX_PATH] = {};
	const HMODULE loaded = GetModuleHandleW(L"xlive.dll");
	GetModuleFileNameW(loaded, path, MAX_PATH);
	FILE* report = _wfopen(argv[1], L"w");
	if (!report) return 100;
	std::fwprintf(report, L"%s\nsame %d\nhook %d\n", path, LoadLibraryW(L"xlive.dll") == loaded ? 1 : 0,
		GetModuleHandleW(L"SfxtProbeHook.dll") ? 1 : 0);
	std::fclose(report);
	return code;
}