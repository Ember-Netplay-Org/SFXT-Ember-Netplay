// SfxtXliveDll: the built xlive.dll as the game meets it (BUILD_PLAN §3 XD), offline.
//   - before XLiveInitializeEx every ordinal already answers: user 0 is signed in, the network is down;
//   - 5297 opens <SFXT_DATA_DIR>\xlive.log and signs in under the name the loaded sidecar gives (a stand-in
//     SfxtSidecar.dll's "player1" under the name the launcher injects it with,
//     SfxtSidecar.run.dll: xlive/include/EmberSidecar.hxx; I1, I11); a second call only logs; it starts no
//     network (no bridge: the DLL has no link at all);
//   - Ember answers every ordinal itself: foreign handles are refused (5251) or empty (5256), and no compat stub is
//     loaded even with one on the DLL search path (BUILD_PLAN D23).
#include "XliveTypes.hxx"
#include "test_support.hxx"

#include <windows.h>

#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

namespace {

using namespace xlive;

template <typename Fn>
Fn Ordinal(HMODULE module, unsigned ordinal) {
	auto f = reinterpret_cast<Fn>(GetProcAddress(module, MAKEINTRESOURCEA(ordinal)));
	CHECK(f != nullptr);
	return f;
}

std::wstring TempFolder() {
	wchar_t temp[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	// A folder SFXT_DATA_DIR names may not exist yet: xlive.dll makes it, two levels deep here.
	return std::wstring(temp) + L"sfxt-xlive-dll-" + std::to_wstring(GetCurrentProcessId()) + L"\\data";
}

std::string ReadAll(const std::wstring& path) {
	std::ifstream file(path, std::ios::binary);
	std::stringstream text;
	text << file.rdbuf();
	return text.str();
}

} // namespace

int main() {
	const std::wstring data = TempFolder();
	SetEnvironmentVariableW(L"SFXT_DATA_DIR", data.c_str());
	// A stray sfxt_xlive_compat.dll on the search path: Ember's xlive.dll must not load it.
	CHECK(SetDllDirectoryW(L"" SFXT_PROBE_COMPAT_DIR));

	HMODULE xlive = LoadLibraryW(L"" SFXT_XLIVE_DLL);
	CHECK(xlive != nullptr);
	auto initialize = Ordinal<HRESULT(__stdcall*)(void*, DWORD)>(xlive, 5297);
	auto signinState = Ordinal<DWORD(__stdcall*)(DWORD)>(xlive, 5262);
	auto userName = Ordinal<DWORD(__stdcall*)(DWORD, char*, DWORD)>(xlive, 5263);
	auto closeHandle = Ordinal<BOOL(__stdcall*)(HANDLE)>(xlive, 5251);
	auto enumerate = Ordinal<DWORD(__stdcall*)(HANDLE, void*, DWORD, DWORD*, void*)>(xlive, 5256);
	auto sessionCreate = Ordinal<DWORD(__stdcall*)(DWORD, DWORD, DWORD, DWORD, ULONGLONG*, void*, void*, HANDLE*)>(xlive, 5300);

	// The sidecar, as the launcher's start loads it before the game's first GFWL call: its injected copy, under the copy's
	// name (its import first, which sits in a folder of its own). The player's name is its own.
	CHECK(LoadLibraryW(L"" SFXT_PROBE_SIDECAR_DEP) != nullptr);
	wchar_t temp[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	const std::wstring folder = std::wstring(temp) + L"sfxt-xlive-dll-sidecar-" + std::to_wstring(GetCurrentProcessId());
	CreateDirectoryW(folder.c_str(), nullptr);
	const std::wstring copy = folder + L"\\SfxtSidecar.run.dll";
	CHECK(CopyFileW(L"" SFXT_PROBE_SIDECAR, copy.c_str(), FALSE));
	CHECK(LoadLibraryW(copy.c_str()) != nullptr);

	// Before XLiveInitializeEx: the defaults. The user is signed in from the first call, and the network is down.
	char name[16] = {};
	CHECK_EQ(signinState(0), kSigninToLive);
	CHECK_EQ(userName(0, name, sizeof name), DWORD{ERROR_SUCCESS});
	CHECK_EQ(std::string(name), std::string("Player"));

	CHECK_EQ(initialize(nullptr, 0x00030000), S_OK);
	CHECK_EQ(initialize(nullptr, 0x00030000), S_OK);   // a second call only logs
	CHECK_EQ(signinState(0), kSigninToLive);
	CHECK_EQ(userName(0, name, sizeof name), DWORD{ERROR_SUCCESS});
	CHECK_EQ(std::string(name), std::string("player1"));

	// A session cannot be made: LIVE is not available, and the handle the game would close is -1.
	HANDLE session = nullptr;
	CHECK_EQ(sessionCreate(0x2F, 0, 5, 1, nullptr, nullptr, nullptr, &session), kErrorNotLoggedOn);
	CHECK(session == INVALID_HANDLE_VALUE);

	// Handles that are not Ember's: refused, and enumerated as empty (an offline enumerator's -1, §10b).
	CHECK(!closeHandle(reinterpret_cast<HANDLE>(0x1234)));
	CHECK(!closeHandle(INVALID_HANDLE_VALUE));
	DWORD items = 5;
	CHECK_EQ(enumerate(INVALID_HANDLE_VALUE, nullptr, 0, &items, nullptr), DWORD{ERROR_NO_MORE_FILES});
	CHECK_EQ(items, DWORD{0});
	CHECK(GetModuleHandleW(L"sfxt_xlive_compat.dll") == nullptr);

	const std::string log = ReadAll(data + L"\\xlive.log");
	CHECK(log.find("xlive: XLiveInitializeEx -> 0") != std::string::npos);
	CHECK(log.find("xlive: signed in locally as player1") != std::string::npos);
	CHECK(log.find("xlive: ordinals: all 114 Ember's own (offline: no network, no LIVE)") != std::string::npos);
	CHECK(log.find("xlive: XSessionCreate -> 1245 (not signed in to LIVE) (offline, first call)") != std::string::npos);
	CHECK(log.find("compat sfxt_xlive_compat.dll") == std::string::npos);
	std::puts("SfxtXliveDll: ok");
	return 0;
}
