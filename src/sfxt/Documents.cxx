// The game's Documents folder per instance (Documents.hxx): SHGetFolderPathA/W answer CSIDL_PERSONAL with the
// instance's folder. RX3 found the game asks SHGetFolderPathA(0, 5, 0, 0) for its save root (C 0x5CA5EB) and for
// config.ini's (C 0xAF13BF "$Windows/ProfilePath"); rx3.js did exactly this redirect in runs 1-9b (SAVES.md §2).
#include "Documents.hxx"

#include <windows.h>

#include <cstdlib>
#include <cwchar>

#include "Instance.hxx"
#include "Sfxt.hxx"
#include "../game/HookSet.hxx"

namespace sfxt::documents {
namespace {

using FolderPathAFn = HRESULT(WINAPI*)(HWND, int, HANDLE, DWORD, LPSTR);
using FolderPathWFn = HRESULT(WINAPI*)(HWND, int, HANDLE, DWORD, LPWSTR);
FolderPathAFn g_folderPathA;
FolderPathWFn g_folderPathW;
std::wstring g_root;   // <data dir>\documents
char g_rootA[MAX_PATH]; // the same in the ANSI code page

HRESULT WINAPI FolderPathAHook(HWND window, int csidl, HANDLE token, DWORD flags, LPSTR path) {
	const HRESULT result = g_folderPathA(window, csidl, token, flags, path);
	if (SUCCEEDED(result) && path && IsPersonal(csidl)) strcpy_s(path, MAX_PATH, g_rootA);
	return result;
}

HRESULT WINAPI FolderPathWHook(HWND window, int csidl, HANDLE token, DWORD flags, LPWSTR path) {
	const HRESULT result = g_folderPathW(window, csidl, token, flags, path);
	if (SUCCEEDED(result) && path && IsPersonal(csidl)) wcscpy_s(path, MAX_PATH, g_root.c_str());
	return result;
}

} // namespace

void Attach(game::HookSet& hooks) {
	if (!Redirects(getenv("SFXT_DOCUMENTS"))) {
		Log("sidecar: documents player");
		return;
	}
	g_root = Root(instance::DataDir());
	// The game takes the path in the ANSI code page into a MAX_PATH buffer and appends CAPCOM\SFTK\savedata\<xuid>\save.dat
	// (about 50 more characters); a folder it cannot spell exactly stays the player's.
	BOOL lossy = FALSE;
	const int n = g_root.empty() || g_root.size() > MAX_PATH - 64
	                  ? 0
	                  : WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, g_root.c_str(), -1, g_rootA, MAX_PATH, nullptr, &lossy);
	if (!n || lossy) {
		Log("sidecar: documents player (SFXT_DOCUMENTS=instance, but the data dir is not usable as the game's Documents: %s)",
		    g_root.empty() ? "not known" : "too long or not in the ANSI code page");
		return;
	}
	// Its parent is the data dir, which DataDirFromEnvironment made (DataDir.hxx), so one level does it; kernel32 only,
	// as this runs under the loader lock.
	const DWORD made = CreateDirectoryW(g_root.c_str(), nullptr) ? ERROR_SUCCESS : GetLastError();
	if (made != ERROR_SUCCESS && made != ERROR_ALREADY_EXISTS) {
		Log("sidecar: documents player (SFXT_DOCUMENTS=instance, but %s could not be made: error %lu)", g_rootA, made);
		return;
	}
	// The sidecar imports shell32 (cmake/sfxt_25_notices.cmake), so it is loaded before this runs: this only takes a reference.
	HMODULE shell = LoadLibraryW(L"shell32.dll");
	g_folderPathA = shell ? reinterpret_cast<FolderPathAFn>(GetProcAddress(shell, "SHGetFolderPathA")) : nullptr;
	g_folderPathW = shell ? reinterpret_cast<FolderPathWFn>(GetProcAddress(shell, "SHGetFolderPathW")) : nullptr;
	if (!g_folderPathA || !g_folderPathW) {
		Log("sidecar: documents player (SFXT_DOCUMENTS=instance, but shell32 has no SHGetFolderPathA/W)");
		return;
	}
	hooks.AttachSystem(reinterpret_cast<void**>(&g_folderPathA), reinterpret_cast<void*>(&FolderPathAHook), "SHGetFolderPathA");
	hooks.AttachSystem(reinterpret_cast<void**>(&g_folderPathW), reinterpret_cast<void*>(&FolderPathWHook), "SHGetFolderPathW");
	Log("sidecar: documents %s", g_rootA);
}

} // namespace sfxt::documents
