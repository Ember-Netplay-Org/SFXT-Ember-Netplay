#include "Redirect.hxx"

#include <windows.h>

#include <cstdio>
#include <unordered_map>
#include <vector>

#include "Patch.hxx"
#include "../net/VoiceLanguage.hxx"
#include "../../game/HookSet.hxx"

namespace sfxt::patch {
namespace {

std::wstring g_prefix;  // the game folder's full path + '\', lower case
std::wstring g_overlay; // the overlay folder's full path
std::unordered_map<std::wstring, std::wstring> g_served; // lower-case game-relative path -> overlay file

decltype(&CreateFileW) g_createFileW = CreateFileW;
decltype(&CreateFileA) g_createFileA = CreateFileA;
decltype(&GetFileAttributesW) g_attributesW = GetFileAttributesW;
decltype(&GetFileAttributesA) g_attributesA = GetFileAttributesA;
decltype(&GetFileAttributesExW) g_attributesExW = GetFileAttributesExW;
decltype(&GetFileAttributesExA) g_attributesExA = GetFileAttributesExA;
decltype(&FindFirstFileW) g_findW = FindFirstFileW;
decltype(&FindFirstFileA) g_findA = FindFirstFileA;
decltype(&FindFirstFileExW) g_findExW = FindFirstFileExW;

std::wstring Lower(std::wstring s) {
	if (!s.empty()) LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, s.data(), static_cast<int>(s.size()), s.data(), static_cast<int>(s.size()), nullptr, nullptr, 0);
	return s;
}

std::wstring Full(const wchar_t* path) {
	wchar_t buffer[MAX_PATH * 2];
	const DWORD n = GetFullPathNameW(path, static_cast<DWORD>(std::size(buffer)), buffer, nullptr);
	return n && n < std::size(buffer) ? std::wstring(buffer, n) : std::wstring();
}

std::wstring FromAnsi(const char* s) {
	if (!s) return {};
	const int n = MultiByteToWideChar(CP_ACP, 0, s, -1, nullptr, 0);
	if (n <= 0) return {};
	std::wstring out(n - 1, L'\0');
	MultiByteToWideChar(CP_ACP, 0, s, -1, out.data(), n);
	return out;
}

void (*g_log)(const wchar_t*, const wchar_t*);
volatile LONG g_logged;

// A read of one file (not a wildcard search, not a device): the overlay's copy, or empty.
std::wstring Lookup(const wchar_t* path) {
	if (g_served.empty() || !path || !*path || wcspbrk(path, L"*?") || !wcsncmp(path, L"\\\\.\\", 4)) return {};
	const std::wstring full = Lower(Full(path));
	if (full.size() <= g_prefix.size() || full.compare(0, g_prefix.size(), g_prefix)) return {};
	auto it = g_served.find(full.substr(g_prefix.size()));
	if (it == g_served.end()) return {};
	if (g_log && InterlockedIncrement(&g_logged) <= 200) g_log(path, it->second.c_str());
	return it->second;
}

constexpr DWORD kWriteAccess = GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA | DELETE | WRITE_DAC | WRITE_OWNER;

bool ReadOnly(DWORD access, DWORD disposition) { return disposition == OPEN_EXISTING && !(access & kWriteAccess); }

HANDLE WINAPI CreateFileWHook(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disposition, DWORD flags, HANDLE templ) {
	if (ReadOnly(access, disposition))
		if (const std::wstring to = Lookup(name); !to.empty()) return g_createFileW(to.c_str(), access, share, sa, disposition, flags, templ);
	return g_createFileW(name, access, share, sa, disposition, flags, templ);
}

HANDLE WINAPI CreateFileAHook(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disposition, DWORD flags, HANDLE templ) {
	if (ReadOnly(access, disposition) && !g_served.empty())
		if (const std::wstring to = Lookup(FromAnsi(name).c_str()); !to.empty()) return g_createFileW(to.c_str(), access, share, sa, disposition, flags, templ);
	return g_createFileA(name, access, share, sa, disposition, flags, templ);
}

DWORD WINAPI GetFileAttributesWHook(LPCWSTR name) {
	const std::wstring to = Lookup(name);
	return g_attributesW(to.empty() ? name : to.c_str());
}

DWORD WINAPI GetFileAttributesAHook(LPCSTR name) {
	if (!g_served.empty())
		if (const std::wstring to = Lookup(FromAnsi(name).c_str()); !to.empty()) return g_attributesW(to.c_str());
	return g_attributesA(name);
}

BOOL WINAPI GetFileAttributesExWHook(LPCWSTR name, GET_FILEEX_INFO_LEVELS level, LPVOID info) {
	const std::wstring to = Lookup(name);
	return g_attributesExW(to.empty() ? name : to.c_str(), level, info);
}

BOOL WINAPI GetFileAttributesExAHook(LPCSTR name, GET_FILEEX_INFO_LEVELS level, LPVOID info) {
	if (!g_served.empty())
		if (const std::wstring to = Lookup(FromAnsi(name).c_str()); !to.empty()) return g_attributesExW(to.c_str(), level, info);
	return g_attributesExA(name, level, info);
}

HANDLE WINAPI FindFirstFileWHook(LPCWSTR name, LPWIN32_FIND_DATAW data) {
	const std::wstring to = Lookup(name);
	return g_findW(to.empty() ? name : to.c_str(), data);
}

HANDLE WINAPI FindFirstFileAHook(LPCSTR name, LPWIN32_FIND_DATAA data) {
	if (!g_served.empty())
		if (const std::wstring to = Lookup(FromAnsi(name).c_str()); !to.empty()) {
			WIN32_FIND_DATAW w;
			HANDLE h = g_findW(to.c_str(), &w);
			if (h != INVALID_HANDLE_VALUE) { // the A caller gets the A form of the same entry
				memcpy(data, &w, offsetof(WIN32_FIND_DATAW, cFileName));
				WideCharToMultiByte(CP_ACP, 0, w.cFileName, -1, data->cFileName, MAX_PATH, nullptr, nullptr);
				WideCharToMultiByte(CP_ACP, 0, w.cAlternateFileName, -1, data->cAlternateFileName, 14, nullptr, nullptr);
			}
			return h;
		}
	return g_findA(name, data);
}

HANDLE WINAPI FindFirstFileExWHook(LPCWSTR name, FINDEX_INFO_LEVELS level, LPVOID data, FINDEX_SEARCH_OPS op, LPVOID filter, DWORD flags) {
	const std::wstring to = Lookup(name);
	return g_findExW(to.empty() ? name : to.c_str(), level, data, op, filter, flags);
}

void Index(const std::wstring& game, const std::wstring& overlay, const std::vector<std::wstring>& paths) {
	g_overlay = Full(overlay.c_str());
	g_prefix = Lower(Full(game.c_str()));
	if (!g_prefix.empty() && g_prefix.back() != L'\\') g_prefix += L'\\';
	g_served.clear();
	for (std::wstring p : paths) {
		for (auto& c : p)
			if (c == L'/') c = L'\\';
		while (!p.empty() && p[0] == L'\\') p.erase(0, 1);
		if (!p.empty()) g_served[Lower(p)] = g_overlay + L"\\" + p;
	}
}

template <class F> void Hook(game::HookSet& hooks, F& real, F hook, const char* name) {
	hooks.AttachSystem(reinterpret_cast<void**>(&real), reinterpret_cast<void*>(hook), name);
}

} // namespace

void SetRedirectLog(void (*log)(const wchar_t*, const wchar_t*)) { g_log = log; }

void SetRedirect(const std::wstring& game, const std::wstring& overlay, const std::wstring* paths, size_t count) {
	Index(game, overlay, std::vector<std::wstring>(paths, paths + count));
}

std::wstring Redirected(const std::wstring& path) { return Lookup(path.c_str()); }

std::string DataFingerprint(const std::wstring& manifest, const std::wstring& game) {
	Manifest m;
	std::string error;
	if (!LoadManifest(manifest, m, error)) return {};
	// The game's own paths: the hooks serve the overlay's copy when they are live, so these are the bytes the
	// game reads whether the hooks attached, failed or were never asked for (SFXT_PATCH=0).
	return Fingerprint(m, [&game](const std::string& relative) {
		std::wstring rel = Widen(relative);
		for (auto& c : rel)
			if (c == L'/') c = L'\\';
		return game + L"\\" + rel;
	});
}

DataNames GameDataNames(const std::wstring& manifest, const std::wstring& game) {
	Manifest m;
	std::string error;
	if (!LoadManifest(manifest, m, error)) return {};
	const std::string release = Release(m, FolderResolver(game)); // the hooks serve the overlay's copies, as above
	return {m.Name(m.target), m.Outdated(release) ? UpdateNote(m, release) : std::string()};
}

void ClearRedirect() { g_served.clear(); }

size_t AttachRedirect(game::HookSet& hooks, const std::wstring& game, const std::wstring& overlay) {
	std::vector<std::wstring> paths;
	for (const std::string& p : ReadOverlayIndex(overlay)) paths.push_back(Widen(p));
	// Ember's own language setting (net/VoiceLanguage.hxx kLanguageFile), which the launcher writes beside the overlay's files.
	if (FileSize(overlay + L"\\" + net::kLanguageFile) >= 0) paths.push_back(net::kLanguageFile);
	Index(game, overlay, paths);
	if (g_served.empty() || Inside(game, g_overlay)) {
		g_served.clear();
		return 0;
	}
	// The kernel32 exports: Detours follows them to kernelbase, so the game, d3dx9 and the CRI middleware
	// are all covered.
	Hook(hooks, g_createFileW, CreateFileWHook, "CreateFileW");
	Hook(hooks, g_createFileA, CreateFileAHook, "CreateFileA");
	Hook(hooks, g_attributesW, GetFileAttributesWHook, "GetFileAttributesW");
	Hook(hooks, g_attributesA, GetFileAttributesAHook, "GetFileAttributesA");
	Hook(hooks, g_attributesExW, GetFileAttributesExWHook, "GetFileAttributesExW");
	Hook(hooks, g_attributesExA, GetFileAttributesExAHook, "GetFileAttributesExA");
	Hook(hooks, g_findW, FindFirstFileWHook, "FindFirstFileW");
	Hook(hooks, g_findA, FindFirstFileAHook, "FindFirstFileA");
	Hook(hooks, g_findExW, FindFirstFileExWHook, "FindFirstFileExW");
	return g_served.size();
}

} // namespace sfxt::patch
