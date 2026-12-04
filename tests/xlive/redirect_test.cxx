// SfxtXliveRedirect: the launcher's import redirect (src/sfxt/XliveRedirect.cxx) on a stand-in game, no game needed.
// A temp "game folder" holds SfxtProbeGame.exe (imports xlive.dll by ordinal only, as SFTK.exe), a decoy xlive.dll
// (the game folder's own) and a stray sfxt_xlive_compat.dll. Started as is, the probe gets the decoy. Started
// suspended and redirected, as the launcher does, it gets Ember's xlive.dll from the build folder: Ember answers both
// ordinals itself (an offline one too, BUILD_PLAN D23), the stray stub is never loaded, and a later
// LoadLibrary("xlive.dll") returns the same module. Both with plain CreateProcess and with Detours injecting a DLL first
// (the launcher's path).
#include "XliveRedirect.hxx"
#include "test_support.hxx"

#include <windows.h>

#include <detours/detours.h>

#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

namespace {

constexpr DWORD kDecoyAnswer = 7;    // 75 = 0, 5002 = 7 (probe_dll.cxx)
constexpr DWORD kEmberAnswer = 110;  // 75 = 0x0B (XNetGetEthernetLinkStatus), 5002 = 0 (S_OK): Ember's own XLiveRender
constexpr DWORD kWaitMs = 10000;

std::wstring Wide(const char* text) { return std::wstring(text, text + std::strlen(text)); }

std::wstring FullPath(const char* path) {
	wchar_t full[MAX_PATH];
	CHECK(GetFullPathNameW(Wide(path).c_str(), MAX_PATH, full, nullptr) > 0);
	return full;
}

std::wstring Folder() {
	wchar_t temp[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	std::wstring dir = std::wstring(temp) + L"sfxt-redirect-" + std::to_wstring(GetCurrentProcessId());
	CreateDirectoryW(dir.c_str(), nullptr);
	return dir;
}

std::wstring ReadAll(const std::wstring& path) {
	std::wifstream file(path);
	std::wstringstream text;
	text << file.rdbuf();
	return text.str();
}

struct Run {
	DWORD exitCode = 0;
	std::wstring report;
};

enum class Start { Plain, Redirected, DetoursRedirected };

Run StartProbe(const std::wstring& folder, Start how, const std::wstring& xlive) {
	const std::wstring exe = folder + L"\\SfxtProbeGame.exe";
	const std::wstring report = folder + L"\\report.txt";
	DeleteFileW(report.c_str());
	std::wstring cmd = L"\"" + exe + L"\" \"" + report + L"\"";
	STARTUPINFOW si{sizeof si};
	PROCESS_INFORMATION pi{};
	const DWORD flags = how == Start::Plain ? 0 : CREATE_SUSPENDED;
	if (how == Start::DetoursRedirected) {
		const std::string hook = SFXT_PROBE_HOOK;
		LPCSTR dlls[] = {hook.c_str()};
		CHECK(DetourCreateProcessWithDllsW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, flags, nullptr, folder.c_str(), &si,
			&pi, 1, dlls, nullptr));
	} else {
		CHECK(CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, flags, nullptr, folder.c_str(), &si, &pi));
	}
	if (how != Start::Plain) {
		std::wstring why;
		const bool redirected = sfxt::launcher::RedirectImport(pi.hProcess, "xlive.dll", xlive, why);
		if (!redirected) std::fwprintf(stderr, L"redirect failed: %s\n", why.c_str());
		CHECK(redirected);
		CHECK(ResumeThread(pi.hThread) != DWORD(-1));
	}
	CHECK_EQ(WaitForSingleObject(pi.hProcess, kWaitMs), DWORD{WAIT_OBJECT_0});
	Run run;
	GetExitCodeProcess(pi.hProcess, &run.exitCode);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	run.report = ReadAll(report);
	return run;
}

bool Has(const std::wstring& text, const std::wstring& part) {
	auto lower = [](std::wstring s) {
		CharLowerBuffW(&s[0], static_cast<DWORD>(s.size()));
		return s;
	};
	return lower(text).find(lower(part)) != std::wstring::npos;
}

// An exe without an xlive.dll import is refused, and left suspended for the caller to end.
void CheckRefusesWithoutImport(const std::wstring& xlive) {
	wchar_t self[MAX_PATH];
	GetModuleFileNameW(nullptr, self, MAX_PATH);
	std::wstring cmd = L"\"" + std::wstring(self) + L"\"";
	STARTUPINFOW si{sizeof si};
	PROCESS_INFORMATION pi{};
	CHECK(CreateProcessW(self, &cmd[0], nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, nullptr, &si, &pi));
	std::wstring why;
	CHECK(!sfxt::launcher::RedirectImport(pi.hProcess, "xlive.dll", xlive, why));
	CHECK(Has(why, L"does not import xlive.dll"));
	TerminateProcess(pi.hProcess, 0);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
}

} // namespace

int main() {
	const std::wstring folder = Folder();
	CHECK(CopyFileW(FullPath(SFXT_PROBE_GAME).c_str(), (folder + L"\\SfxtProbeGame.exe").c_str(), FALSE));
	CHECK(CopyFileW(FullPath(SFXT_PROBE_DECOY).c_str(), (folder + L"\\xlive.dll").c_str(), FALSE));
	CHECK(CopyFileW(FullPath(SFXT_PROBE_COMPAT).c_str(), (folder + L"\\sfxt_xlive_compat.dll").c_str(), FALSE));
	const std::wstring ember = FullPath(SFXT_XLIVE_DLL);

	// The game folder's own, unless redirected.
	Run plain = StartProbe(folder, Start::Plain, ember);
	CHECK_EQ(plain.exitCode, kDecoyAnswer);
	CHECK(Has(plain.report, folder + L"\\xlive.dll"));

	for (Start how : {Start::Redirected, Start::DetoursRedirected}) {
		Run run = StartProbe(folder, how, ember);
		if (run.exitCode != kEmberAnswer) std::fwprintf(stderr, L"exit %lu, report:\n%s\n", run.exitCode, run.report.c_str());
		CHECK_EQ(run.exitCode, kEmberAnswer);
		CHECK(Has(run.report, ember + L"\n"));
		CHECK(Has(run.report, L"same 1"));
		CHECK(Has(run.report, L"compat 0"));
		CHECK(Has(run.report, how == Start::DetoursRedirected ? L"hook 1" : L"hook 0"));
	}

	CheckRefusesWithoutImport(ember);
	std::puts("SfxtXliveRedirect: ok");
	return 0;
}
