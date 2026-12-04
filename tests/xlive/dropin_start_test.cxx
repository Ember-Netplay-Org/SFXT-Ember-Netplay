// SfxtXliveDropInStart: Ember's xlive.dll from the build in a made-up drop-in layout, no game needed.
//   <tmp>\game\  SfxtProbeDropInGame.exe (imports xlive.dll by ordinal, its own entry point), xlive.dll, ember.ini
//   <tmp>\ember\ SfxtSidecar.dll (SfxtProbeSidecar: Ember's version) + SfxtProbeSidecarDep.dll, sfxt.env
//   <tmp>\old\   SfxtSidecar.dll (SfxtProbeSidecarOld: another version) + SfxtProbeSidecarDep.dll
// Started as a player starts SFTK.exe (CreateProcess, nothing injected), the stand-in game's entry point finds the
// sidecar loaded, with the launcher's environment in getenv, and its own first bytes put back. The launcher's marker,
// a sidecar of another version, a missing Ember folder, Enabled=0 and no ember.ini each start it without the sidecar,
// and always on Ember's xlive.dll.
#include "test_support.hxx"

#include <windows.h>

#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr DWORD kEmberAnswer = 0x0B;   // XNetGetEthernetLinkStatus (75): the game got Ember's xlive.dll
constexpr DWORD kWaitMs = 15000;

std::wstring Wide(const char* text) { return std::wstring(text, text + std::strlen(text)); }

std::wstring FullPath(const char* path) {
	wchar_t full[MAX_PATH];
	CHECK(GetFullPathNameW(Wide(path).c_str(), MAX_PATH, full, nullptr) > 0);
	return full;
}

std::string Narrow(const std::wstring& s) {
	std::string out;
	for (wchar_t c : s) out += c < 0x80 ? static_cast<char>(c) : '?';   // the temp paths and reports are ASCII
	return out;
}

void Copy(const char* from, const std::wstring& to) { CHECK(CopyFileW(FullPath(from).c_str(), to.c_str(), FALSE)); }

void Write(const std::wstring& path, const std::string& text) {
	std::ofstream file(path, std::ios::binary);
	file << text;
	CHECK(file.good());
}

std::wstring ReadAll(const std::wstring& path) {
	std::wifstream file(path);
	std::wstringstream text;
	text << file.rdbuf();
	return text.str();
}

struct Run {
	DWORD exitCode = 0;
	std::map<std::wstring, std::wstring> report;
	std::wstring text;
};

// The test's environment without SFXT_* and PROBE_*, plus `extra`: what a player's shortcut would give the game, but
// for SFXT_INSTANCE: the stand-in game is one of several by design (another worktree's run, a real game on this PC), so
// the one-game rule (OneGame.hxx) must not refuse it and leave its message box up.
std::vector<wchar_t> Environment(const std::map<std::wstring, std::wstring>& extra) {
	std::vector<wchar_t> block;
	wchar_t* all = GetEnvironmentStringsW();
	for (const wchar_t* p = all; *p; p += std::wcslen(p) + 1) {
		const std::wstring entry = p;
		if (!_wcsnicmp(p, L"SFXT_", 5) || !_wcsnicmp(p, L"PROBE_", 6) || !_wcsnicmp(p, L"SteamAppId=", 11)) continue;
		block.insert(block.end(), entry.begin(), entry.end());
		block.push_back(0);
	}
	FreeEnvironmentStringsW(all);
	const std::wstring instance = L"SFXT_INSTANCE=" + std::to_wstring(GetCurrentProcessId());
	block.insert(block.end(), instance.begin(), instance.end());
	block.push_back(0);
	for (const auto& [k, v] : extra) {
		const std::wstring entry = k + L"=" + v;
		block.insert(block.end(), entry.begin(), entry.end());
		block.push_back(0);
	}
	block.push_back(0);
	return block;
}

Run Start(const std::wstring& game, const std::map<std::wstring, std::wstring>& extra = {}) {
	const std::wstring exe = game + L"\\SfxtProbeDropInGame.exe";
	const std::wstring report = game + L"\\report.txt";
	DeleteFileW(report.c_str());
	std::wstring cmd = L"\"" + exe + L"\" \"" + report + L"\"";
	std::vector<wchar_t> env = Environment(extra);
	STARTUPINFOW si{sizeof si};
	PROCESS_INFORMATION pi{};
	CHECK(CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, CREATE_UNICODE_ENVIRONMENT, env.data(), game.c_str(),
		&si, &pi));
	CHECK_EQ(WaitForSingleObject(pi.hProcess, kWaitMs), DWORD{WAIT_OBJECT_0});
	Run run;
	GetExitCodeProcess(pi.hProcess, &run.exitCode);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	run.text = ReadAll(report);
	std::wistringstream lines(run.text);
	std::wstring line;
	while (std::getline(lines, line)) {
		const size_t space = line.find(L' ');
		if (space != std::wstring::npos) run.report[line.substr(0, space)] = line.substr(space + 1);
	}
	if (run.exitCode != kEmberAnswer) std::fprintf(stderr, "exit %lu, report:\n%s\n", run.exitCode, Narrow(run.text).c_str());
	CHECK_EQ(run.exitCode, kEmberAnswer);
	CHECK_EQ(Narrow(run.report[L"restored"]), std::string("1"));
	return run;
}

void ExpectSidecar(const Run& run, const std::string& seen) {
	if (run.report.at(L"entry") != L"1") std::fprintf(stderr, "report:\n%s\n", Narrow(run.text).c_str());
	CHECK_EQ(Narrow(run.report.at(L"entry")), std::string("1"));
	CHECK_EQ(Narrow(run.report.at(L"sidecar")), std::string("1"));
	CHECK_EQ(Narrow(run.report.at(L"seen")), seen);
}

void ExpectNoSidecar(const Run& run) {
	if (run.report.at(L"sidecar") != L"0") std::fprintf(stderr, "report:\n%s\n", Narrow(run.text).c_str());
	CHECK_EQ(Narrow(run.report.at(L"entry")), std::string("0"));
	CHECK_EQ(Narrow(run.report.at(L"sidecar")), std::string("0"));
}

} // namespace

int main() {
	wchar_t temp[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	const std::wstring root = std::wstring(temp) + L"sfxt-dropin-" + std::to_wstring(GetCurrentProcessId());
	const std::wstring game = root + L"\\game", ember = root + L"\\ember", old = root + L"\\old";
	for (const std::wstring& dir : {root, game, ember, old}) CreateDirectoryW(dir.c_str(), nullptr);
	Copy(SFXT_PROBE_DROPIN_GAME, game + L"\\SfxtProbeDropInGame.exe");
	Copy(SFXT_XLIVE_DLL, game + L"\\xlive.dll");
	Copy(SFXT_PROBE_SIDECAR, ember + L"\\SfxtSidecar.dll");
	Copy(SFXT_PROBE_SIDECAR_DEP, ember + L"\\SfxtProbeSidecarDep.dll");
	Copy(SFXT_PROBE_SIDECAR_OLD, old + L"\\SfxtSidecar.dll");
	Copy(SFXT_PROBE_SIDECAR_DEP, old + L"\\SfxtProbeSidecarDep.dll");
	Write(ember + L"\\sfxt.env", "# the Ember folder's own, as beside the launcher\r\nPROBE_ENV_FILE=1\r\n");
	const std::wstring ini = game + L"\\ember.ini";
	const std::string emberData = Narrow(ember) + "\\data";

	// Started by itself, as XLiveLessNess was: the sidecar before the entry point, with the launcher's environment.
	Write(ini, "EmberDir=..\\ember\r\n");
	ExpectSidecar(Start(game), "data=" + emberData + ";fast=1;envfile=1;steam=(unset);dep=1");

	// The user's own data dir and fast boot are kept; Portable=0 leaves the data dir to the usual rule.
	ExpectSidecar(Start(game, {{L"SFXT_DATA_DIR", L"C:\\elsewhere"}, {L"SFXT_FAST_BOOT", L"0"}}),
		"data=C:\\elsewhere;fast=0;envfile=1;steam=(unset);dep=1");
	Write(ini, "EmberDir=" + Narrow(ember) + "\r\nPortable=0\r\n");
	ExpectSidecar(Start(game), "data=(unset);fast=1;envfile=1;steam=(unset);dep=1");

	// The launcher's start: its sidecar is injected, ember.ini is not read.
	Write(ini, "EmberDir=..\\ember\r\n");
	ExpectNoSidecar(Start(game, {{L"SFXT_LAUNCHED", L"1"}}));

	// Not this xlive.dll's version, no Ember folder, switched off, or no ember.ini: the game on Ember's plain xlive.
	Write(ini, "EmberDir=..\\old\r\n");
	ExpectNoSidecar(Start(game));
	Write(ini, "EmberDir=..\\missing\r\n");
	ExpectNoSidecar(Start(game));
	Write(ini, "EmberDir=..\\ember\r\nEnabled=0\r\n");
	ExpectNoSidecar(Start(game));
	Write(ini, "Portable=1\r\n");
	ExpectNoSidecar(Start(game));
	CHECK(DeleteFileW(ini.c_str()));
	ExpectNoSidecar(Start(game));

	std::puts("SfxtXliveDropInStart: ok");
	return 0;
}
