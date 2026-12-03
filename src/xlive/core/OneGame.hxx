// One game per player. Several games can run on one PC (Instance.hxx: the multi-instance boot patch, built into the
// Community exe) for the e2e harness, whose instances each have their own data folder and port base. A player's games
// have neither: they share %APPDATA%\sfxt and port base 17000, so the xlive of every one dials the bridge of whichever
// hosts a room, the bridge serves the first and refuses the rest twice a second each, and the host can be the one
// refused (Bugsink SFXT-EMBER-NETPLAY-14, 2026-11-28: three games, "waiting for a seat: no progress in 60.0 s"). So
// both of Ember's starts, the launcher and the drop-in, refuse a second game unless SFXT_INSTANCE says the run means
// several.
// The rule is a named mutex, not a look at the process list: the launcher starts the game only after its own checks
// and boxes, so a second launcher in that time would see no game yet, and two games started together would each see
// the other. Whoever creates the mutex starts; the sidecar holds it too (HoldOneGame), so it lives as long as the game
// does, whatever becomes of the launcher. The process list only gives the message its process id.
// Header-only, as DataDir.hxx: the launcher and the sidecar link no xlive code (D24).
#pragma once

#include <windows.h>
#include <tlhelp32.h>

#include <string>

namespace xlive {

// Per session, as the bridge's port-ready event (Instance.hxx).
constexpr const wchar_t* kOneGameMutex = L"Local\\SfxtEmberOneGame";

// SFXT_INSTANCE set (I11: the e2e harness sets it for every instance): several games on this PC are meant.
inline bool SeveralGamesMeant(const wchar_t* instanceEnv) { return instanceEnv && *instanceEnv; }

// True when this process is the one that starts the game: it created the mutex, which it keeps until it ends (never
// closed). False when another start has it, also one this process may not open (a start run elevated, or by another
// user: access denied means the mutex exists). A mutex that cannot be made for any other reason refuses nobody.
inline bool ClaimOneGame(const wchar_t* name = kOneGameMutex) {
	const HANDLE mutex = CreateMutexW(nullptr, FALSE, name);
	if (!mutex) return GetLastError() != ERROR_ACCESS_DENIED;
	if (GetLastError() != ERROR_ALREADY_EXISTS) return true;
	CloseHandle(mutex);
	return false;
}

// The game itself keeps the claim that started it (the sidecar, once in the game): a launcher that is ended while the
// game runs takes its own handle with it.
inline void HoldOneGame(const wchar_t* name = kOneGameMutex) { CreateMutexW(nullptr, FALSE, name); }

// The id of a running process whose image is named `exe` (no folder, any case) and is not `self`; 0 when there is none
// or the process list could not be read.
inline DWORD OtherProcessNamed(const wchar_t* exe, DWORD self) {
	const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (snapshot == INVALID_HANDLE_VALUE) return 0;
	DWORD found = 0;
	PROCESSENTRY32W entry{};
	entry.dwSize = sizeof entry;
	for (BOOL more = Process32FirstW(snapshot, &entry); more && !found; more = Process32NextW(snapshot, &entry))
		if (entry.th32ProcessID != self && !_wcsicmp(entry.szExeFile, exe)) found = entry.th32ProcessID;
	CloseHandle(snapshot);
	return found;
}

// What the player is told when the game is not started: `exe` is the game's file name, `pid` its running process (0:
// none yet, another start is still at its own checks).
inline std::wstring AlreadyRunningText(const std::wstring& exe, DWORD pid) {
	if (!pid)
		return L"SFxT Ember is already starting Street Fighter X Tekken. Wait for the game to appear. If nothing "
		       L"appears, end SfxtLauncher.exe and " + exe + L" in Task Manager, then start it again.";
	return L"Street Fighter X Tekken is already running (process " + std::to_wstring(pid) +
	       L"). Close it before you start it again. If you see no game window, end " + exe + L" in Task Manager.";
}

} // namespace xlive
