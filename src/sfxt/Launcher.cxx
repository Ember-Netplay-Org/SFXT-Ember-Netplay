// SFxT netplay launcher: starts SFTK.exe with SfxtSidecar.dll injected. Drop this
// and SfxtSidecar.dll, GGPO.dll and sfxt-bridge.exe into the game folder (next to
// SFTK.exe) and run it; with no argument it launches the SFTK.exe beside itself.
// Steam must be running and own the game, the same as launching it normally.
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>

#include <detours/detours.h>

int wmain(int argc, wchar_t** argv) {
	char dll[MAX_PATH];
	GetModuleFileNameA(nullptr, dll, MAX_PATH);
	strrchr(dll, '\\')[1] = '\0';

	// Default to SFTK.exe next to this launcher (drop-in use); an argument overrides.
	std::wstring exe;
	if (argc >= 2) {
		exe = argv[1];
	} else {
		wchar_t self[MAX_PATH];
		GetModuleFileNameW(nullptr, self, MAX_PATH);
		*(wcsrchr(self, L'\\') + 1) = L'\0';
		exe = std::wstring(self) + L"SFTK.exe";
	}
	if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
		MessageBoxW(nullptr, L"SFTK.exe not found. Put this launcher in the game folder, or pass the path.",
		            L"SfxtLauncher", MB_OK | MB_ICONERROR);
		return 2;
	}
	std::wstring dir = exe.substr(0, exe.find_last_of(L"\\/"));
	char built[MAX_PATH];
	strcpy_s(built, dll);
	strcat_s(built, "SfxtSidecar.dll");
	// Inject a copy so a running game never locks the DLL the build writes.
	strcat_s(dll, "SfxtSidecar.run.dll");
	CopyFileA(built, dll, FALSE);
	LPCSTR dlls[] = {dll};
	// The game resolves the sidecar's own imports (fmt, spdlog, zlib1) from its folder
	// and PATH, not from the sidecar's: put this folder first on the PATH it inherits.
	std::string path = std::string(dll, strrchr(dll, '\\') - dll) + ";";
	if (const char* old = getenv("PATH")) path += old;
	SetEnvironmentVariableA("PATH", path.c_str());
	// sfxt.env beside the launcher: KEY=VALUE lines set before the game starts, for
	// machines where a launch line can't carry them (a Steam shortcut on the Deck).
	std::string env = std::string(dll, strrchr(dll, '\\') + 1 - dll) + "sfxt.env";
	if (FILE* f = fopen(env.c_str(), "r")) {
		char line[512];
		while (fgets(line, sizeof line, f)) {
			line[strcspn(line, "\r\n")] = 0;
			if (char* eq = strchr(line, '=')) {
				*eq = 0;
				if (*line && *line != '#') SetEnvironmentVariableA(line, eq + 1);
			}
		}
		fclose(f);
	}

	std::wstring cmd = L"\"" + exe + L"\"";
	STARTUPINFOW si{sizeof(si)};
	PROCESS_INFORMATION pi{};
	if (!DetourCreateProcessWithDllsW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_DEFAULT_ERROR_MODE,
	                                   nullptr, dir.c_str(), &si, &pi, 1, dlls, nullptr)) {
		wchar_t msg[128];
		swprintf_s(msg, L"Could not start the game (error %lu).", GetLastError());
		MessageBoxW(nullptr, msg, L"SfxtLauncher", MB_OK);
		return 1;
	}
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	return 0;
}
