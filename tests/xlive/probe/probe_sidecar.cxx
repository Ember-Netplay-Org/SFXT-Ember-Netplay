// The stand-in sidecars of the drop-in tests (tests/xlive/dropin.cmake), one source built two ways, each named
// SfxtSidecar.dll in a folder of its own and each with a version resource: SfxtProbeSidecar has Ember's version
// (SFXT_EMBER_VERSION), SfxtProbeSidecarOld another one. Both import SfxtProbeSidecarDep.dll, which sits only beside
// them (the drop-in start's altered search path finds it), and say in PROBE_SIDECAR_SEEN what the C runtime's getenv
// gave them in DllMain, which is where the real sidecar reads its settings. Both name the player "player1" through the
// sidecar's export to xlive.dll (xlive/include/SidecarPlayerName.hxx), which SfxtXliveDll reads.
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" __declspec(dllimport) int __cdecl ProbeSidecarDep(void);

extern "C" __declspec(dllexport) void SfxtSidecar() {}

extern "C" __declspec(dllexport) unsigned __cdecl SfxtPlayerName(char* name, unsigned size) {
	if (!size) return 0;
	return strncpy_s(name, size, "player1", _TRUNCATE) == 0 ? static_cast<unsigned>(std::strlen(name)) : 0;
}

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
