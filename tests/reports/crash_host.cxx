// SfxtCrashHost: a stand-in game for the crash self-tests (SfxtCrashReports). It loads the built SfxtSidecar.dll
// (argv[1]) the way the launcher's injection does, so DllMain runs: the sidecar finds no SFxT build here and hooks
// nothing, but its reports start and SFXT_CRASH_TEST=<kind> makes that kind's report, then ends this process. Exits 2
// if the sidecar did not load, 3 if nothing ended the process within a minute.
#include <windows.h>

#include <cwchar>

int wmain(int argc, wchar_t** argv) {
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX); // a crash goes to crashpad, never to a dialog
	if (argc < 2) return 2;
	for (wchar_t* c = argv[1]; *c; ++c)
		if (*c == L'/') *c = L'\\'; // the altered search path takes backslashes only
	if (!LoadLibraryExW(argv[1], nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)) { // its DLLs from its own folder
		std::fwprintf(stderr, L"crash host: %ls did not load (error %lu)\n", argv[1], GetLastError());
		return 2;
	}
	Sleep(60000);
	return 3;
}
