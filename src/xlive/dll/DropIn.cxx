#include "DropIn.hxx"

#include "DropInCore.hxx"
#include "OneGame.hxx"
#include "Version.hxx"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace xlive::dropin {
namespace {

// Written by Arm (DllMain) and the stub, both before the game's first xlive call, on the loader's and then the main
// thread; read once by FlushTo from XLiveInitializeEx. Nothing else runs in between, so no lock.
std::vector<std::string>* g_lines;
std::wstring* g_folder;   // this DLL's folder: ember.ini's
CodePatch g_entry;
// The process's exit codes when the drop-in ends it before the game runs.
constexpr UINT kEntryNotRestoredExit = 0xE0D50001, kAlreadyRunningExit = 0xE0D50002;

void Note(const std::string& line) {
	if (!g_lines) g_lines = new std::vector<std::string>;   // never freed: the process's
	g_lines->push_back(line);
	OutputDebugStringA(("xlive: drop-in: " + line + "\n").c_str());
}

std::string Format(const char* format, ...) {
	char text[1024];
	va_list args;
	va_start(args, format);
	vsnprintf(text, sizeof text, format, args);
	va_end(args);
	return text;
}

std::wstring Folder(const std::wstring& path) {
	const size_t slash = path.find_last_of(L"\\/");
	return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

std::wstring FileName(const std::wstring& path) {
	const size_t slash = path.find_last_of(L"\\/");
	return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring ModulePath(HMODULE module) {
	wchar_t path[MAX_PATH];
	const DWORD n = GetModuleFileNameW(module, path, MAX_PATH);
	return n && n < MAX_PATH ? std::wstring(path, n) : std::wstring();
}

DWORD Attributes(const std::wstring& path) { return GetFileAttributesW(path.c_str()); }
bool IsFile(const std::wstring& path) {
	const DWORD a = Attributes(path);
	return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
bool IsFolder(const std::wstring& path) {
	const DWORD a = Attributes(path);
	return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool Environment(const std::wstring& name, std::wstring& value) {
	const DWORD n = GetEnvironmentVariableW(name.c_str(), nullptr, 0);
	if (!n) return false;
	value.assign(n, L'\0');
	const DWORD got = GetEnvironmentVariableW(name.c_str(), &value[0], n);
	value.resize(got < n ? got : 0);
	return true;
}

// A small text file (ember.ini, sfxt.env); empty when it is missing or over 64 KiB.
std::string ReadText(const std::wstring& path) {
	const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE) return {};
	std::string text;
	LARGE_INTEGER size{};
	if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= 64 * 1024) {
		text.resize(static_cast<size_t>(size.QuadPart));
		DWORD read = 0;
		if (!ReadFile(file, &text[0], static_cast<DWORD>(text.size()), &read, nullptr)) read = 0;
		text.resize(read);
	}
	CloseHandle(file);
	return text;
}

// The ProductVersion string of a file's version resource (SFXT_EMBER_VERSION in Ember's binaries, EmberVersion.rc),
// read without loading the file's code; empty when it has none (an Ember older than DROPIN).
std::string ProductVersion(const std::wstring& path) {
	DWORD handle = 0;
	const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &handle);
	if (!size) return {};
	std::vector<uint8_t> info(size);
	if (!GetFileVersionInfoW(path.c_str(), 0, size, info.data())) return {};
	struct Translation {
		WORD language, codePage;
	};
	Translation* translations = nullptr;
	UINT bytes = 0;
	std::vector<Translation> tried;
	if (VerQueryValueW(info.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translations), &bytes))
		tried.assign(translations, translations + bytes / sizeof(Translation));
	tried.push_back({0x0409, 0x04b0});
	for (const Translation& t : tried) {
		wchar_t query[64];
		swprintf_s(query, L"\\StringFileInfo\\%04x%04x\\ProductVersion", t.language, t.codePage);
		wchar_t* value = nullptr;
		UINT chars = 0;
		if (VerQueryValueW(info.data(), query, reinterpret_cast<void**>(&value), &chars) && value && chars)
			return Narrow(value);
	}
	return {};
}

// One variable for the OS environment (what the bridge the sidecar starts inherits, and GetEnvironmentVariable) and
// for the C runtime's copy (getenv): the CRT read the environment when it started, before this stub, and the sidecar
// shares this DLL's CRT (both /MD), so SetEnvironmentVariable alone would leave getenv on the old values.
void Apply(const std::wstring& name, const std::wstring& value) {
	SetEnvironmentVariableW(name.c_str(), value.c_str());
	if (!value.empty()) _wputenv_s(name.c_str(), value.c_str());
}

void Start() {
	const std::wstring ini = *g_folder + L"\\" + kIniFile;
	const Config config = ParseIni(ReadText(ini));
	for (const std::string& note : config.notes) Note(note);
	if (!config.enabled) return Note("Enabled=0 in ember.ini: the game on Ember's plain xlive.dll, no sidecar");
	if (config.emberDir.empty()) return Note("ember.ini names no EmberDir: no sidecar");
	const std::wstring ember = ResolveEmberDir(*g_folder, config.emberDir);
	if (!IsFolder(ember))
		return Note("the Ember folder " + Narrow(ember) + " (EmberDir=" + Narrow(config.emberDir) + ") is missing: no sidecar");
	Note("Ember folder " + Narrow(ember) + (config.portable ? " (portable)" : ""));

	const auto plan = PlanEnvironment(config, ember, ReadText(ember + L"\\" + kEnvFile), Environment);
	for (const auto& [name, value] : plan) {
		Apply(name, value);
		Note(name == L"PATH" ? "PATH: " + Narrow(ember) + " first" : "set " + Narrow(name) + "=" + Narrow(value));
	}

	// One game per player (OneGame.hxx), once sfxt.env has had its say on SFXT_INSTANCE. Nothing of the game has run.
	std::wstring instance;
	Environment(L"SFXT_INSTANCE", instance);
	if (!SeveralGamesMeant(instance.c_str()) && !ClaimOneGame()) {
		const std::wstring exe = FileName(ModulePath(GetModuleHandleW(nullptr)));
		const DWORD other = OtherProcessNamed(exe.c_str(), GetCurrentProcessId());
		OutputDebugStringA(Format("xlive: drop-in: %s is running already (process %lu): this one ends\n", Narrow(exe).c_str(), other).c_str());
		MessageBoxW(nullptr, AlreadyRunningText(exe, other).c_str(), L"SFxT Ember", MB_ICONWARNING | MB_OK);
		ExitProcess(kAlreadyRunningExit);
	}

	const std::wstring sidecar = ember + L"\\" + kSidecarFile;
	if (!IsFile(sidecar)) return Note(Narrow(sidecar) + " is missing: no sidecar");
	const std::string version = ProductVersion(sidecar);
	if (version != SFXT_EMBER_VERSION) {
		return Note(Format("SfxtSidecar.dll is %s, this xlive.dll %s: not loaded (copy one release's files together)",
			version.empty() ? "of no version (older than drop-in)" : ("version " + version).c_str(), SFXT_EMBER_VERSION));
	}
	if (GetModuleHandleW(kSidecarFile)) return Note("SfxtSidecar.dll is loaded already");
	// Its imports (GGPO, sentry, spdlog, fmt, zlib1) are beside it: the altered search path looks there first.
	if (LoadLibraryExW(sidecar.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH))
		Note("SfxtSidecar.dll " + version + " loaded from " + Narrow(ember));
	else
		Note(Format("SfxtSidecar.dll did not load (error %lu): no sidecar", GetLastError()));
}

void StartFailed() { Note("the start failed with an exception: the game on Ember's plain xlive.dll"); }

// Called by the entry thunk: the original bytes back, Ember up, and the original entry point to go on to.
uintptr_t __stdcall Resume() {
	uint8_t* const entry = g_entry.at;
	if (!Restore(g_entry)) {
		// The JMP is still there: going on would come back here. Nothing of the game has run yet.
		OutputDebugStringA("xlive: drop-in: the entry point's bytes could not be put back\n");
		ExitProcess(kEntryNotRestoredExit);
	}
	__try {
		Start();
	} __except (EXCEPTION_EXECUTE_HANDLER) {
		StartFailed();
	}
	return reinterpret_cast<uintptr_t>(entry);
}

// The exe's entry point jumps here. The stack is the loader's (its return address, the PEB argument): Resume is
// called and returns with it as it was, and the original entry point gets it untouched.
__declspec(naked) void EntryThunk() {
	__asm {
		call Resume
		jmp eax
	}
}

} // namespace

void Arm(HMODULE self) {
	const std::wstring path = ModulePath(self);
	const std::wstring folder = Folder(path);
	if (folder.empty() || !IsFile(folder + L"\\" + kIniFile)) return;   // not a drop-in folder: the launcher's or a test's
	std::wstring value;
	if (Environment(kLaunchedVar, value) && !value.empty())
		return Note("ember.ini ignored: the launcher started the game (SFXT_LAUNCHED)");
	if (GetModuleHandleW(kSidecarFile) || GetModuleHandleW(L"SfxtSidecar.run.dll")) return Note("ember.ini ignored: a sidecar is loaded already");
	const HMODULE exe = GetModuleHandleW(nullptr);
	const std::wstring exeName = FileName(ModulePath(exe));
	if (!ImageImports(exe, Narrow(FileName(path)).c_str()))
		return Note("ember.ini ignored: " + Narrow(exeName) + " does not import " + Narrow(FileName(path)) + " (loaded after its start)");
	const uintptr_t entry = ImageEntryPoint(exe);
	if (!entry) return Note("ember.ini ignored: " + Narrow(exeName) + " has no entry point");
	g_folder = new std::wstring(folder);   // never freed: the process's
	if (!WriteJump(reinterpret_cast<uint8_t*>(entry), reinterpret_cast<const void*>(&EntryThunk), g_entry))
		return Note(Format("could not redirect %s's entry point (error %lu): no sidecar", Narrow(exeName).c_str(), GetLastError()));
	Note(Format("%s's entry point redirected (ember.ini in %s)", Narrow(exeName).c_str(), Narrow(folder).c_str()));
}

void FlushTo(Log& log) {
	if (!g_lines) return;
	for (const std::string& line : *g_lines) log.Printf("drop-in: %s", line.c_str());
	g_lines->clear();
}

} // namespace xlive::dropin
