// The stand-in sidecars of the drop-in tests (tests/xlive/dropin.cmake), one source built two ways, each named
// SfxtSidecar.dll in a folder of its own and each with a version resource: SfxtProbeSidecar has Ember's version
// (SFXT_EMBER_VERSION), SfxtProbeSidecarOld another one. Both import SfxtProbeSidecarDep.dll, which sits only beside
// them (the drop-in start's altered search path finds it), and say in PROBE_SIDECAR_SEEN what the C runtime's getenv
// gave them in DllMain, which is where the real sidecar reads its settings.
#include <windows.h>

#include <cstdio>
#include <cstdlib>

extern "C" __declspec(dllimport) int __cdecl ProbeSidecarDep(void);

extern "C" __declspec(dllexport) void SfxtSidecar() {}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
	if (reason != DLL_PROCESS_ATTACH) return TRUE;
	auto get = [](const char* name) {
		const char* value = std::getenv(name);
		return value ? value : "(unset)";
	};
	char seen[2048];
	std::snprintf(seen, sizeof seen, "data=%s;fast=%s;envfile=%s;steam=%s;dep=%d", get("SFXT_DATA_DIR"), get("SFXT_FAST_BOOT"),
		get("PROBE_ENV_FILE"), get("SteamAppId"), ProbeSidecarDep());
	SetEnvironmentVariableA("PROBE_SIDECAR_SEEN", seen);
	return TRUE;
}
