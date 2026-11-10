// The data folder (BUILD_PLAN §2 I11): SFXT_DATA_DIR, else %APPDATA%\sfxt. The sidecar's sfxt.log, the launcher's
// sfxt-launcher.log and xlive.dll's xlive.log all go there, so the one rule lives here, header-only: under D24 the
// launcher and the sidecar link no xlive code, and each of the three compiles this in.
#pragma once

#include <windows.h>

#include <string>

namespace xlive {

inline bool IsPathSeparator(wchar_t c) { return c == L'\\' || c == L'/'; }

// SFXT_DATA_DIR when set (no trailing slash), else %APPDATA%\sfxt; empty when neither is known.
inline std::wstring ResolveDataDir(const wchar_t* dataDirEnv, const wchar_t* appData) {
	if (dataDirEnv && *dataDirEnv) {
		std::wstring dir = dataDirEnv;
		// "D:\run\" and "D:\run" are one folder; "D:\" keeps its slash (a drive root needs it).
		while (dir.size() > 1 && IsPathSeparator(dir.back()) && dir[dir.size() - 2] != L':') dir.pop_back();
		return dir;
	}
	if (appData && *appData) return std::wstring(appData) + L"\\sfxt";
	return {};
}

// Every missing folder of an absolute path, outermost first (SFXT_DATA_DIR may be a fresh e2e run folder).
inline void CreateDirectories(const std::wstring& path) {
	for (size_t i = 1; i < path.size(); ++i)
		if (IsPathSeparator(path[i])) CreateDirectoryW(path.substr(0, i).c_str(), nullptr);
	CreateDirectoryW(path.c_str(), nullptr);
}

// ResolveDataDir over this process's environment, with every missing folder made; empty when neither is set.
inline std::wstring DataDirFromEnvironment() {
	wchar_t env[MAX_PATH], appData[MAX_PATH];
	const DWORD envLength = GetEnvironmentVariableW(L"SFXT_DATA_DIR", env, MAX_PATH);
	const DWORD appDataLength = GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH);
	std::wstring dir = ResolveDataDir(envLength && envLength < MAX_PATH ? env : nullptr,
	                                  appDataLength && appDataLength < MAX_PATH ? appData : nullptr);
	if (!dir.empty()) CreateDirectories(dir);
	return dir;
}

// A file in a resolved (non-empty) data folder: a drive root already ends in its slash.
inline std::wstring DataFile(const std::wstring& dir, const wchar_t* file) {
	return IsPathSeparator(dir.back()) ? dir + file : dir + L"\\" + file;
}

} // namespace xlive
