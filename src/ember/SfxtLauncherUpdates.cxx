// The launcher's Updates window and its waits (SfxtLauncherUpdates.hxx, docs/design/SFXT_UPDATER.md): the library's own
// window and update steps, under SFxT Ember's product (its theme, words, repository, package and update log).
#include "ember/SfxtLauncherUpdates.hxx"

#include "common/Localization.hxx"
#include "common/ProductIdentity.hxx"
#include "launcher/update/InstallOffer.hxx"
#include "launcher/update/UpdateLogPath.hxx"
#include "launcher/update/github_release_client.hxx"
#include "platform/LocaleWindows.hxx"
#include "platform/Utf8.hxx"
#include "ui/RecoverySurface.hxx"

#include <windows.h>
#include <tlhelp32.h>

#include <vector>

namespace sfxte::launcherupdates {

namespace {

constexpr DWORD kGameWait = 30000;
// The launcher that started the game ends after it, once its last look for a desync report is done (Launcher.cxx
// kLastReportsWait, 15 s).
constexpr DWORD kLauncherWait = 30000;

// This launcher's own path; empty if Windows will not say.
std::wstring OwnPath() {
	wchar_t path[MAX_PATH] = {};
	const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
	return length && length < MAX_PATH ? std::wstring(path, length) : std::wstring();
}

// The other copies of this launcher running from this folder: SYNCHRONIZE handles, closed by the caller.
std::vector<HANDLE> OtherLaunchersHere() {
	std::vector<HANDLE> launchers;
	const std::wstring self = OwnPath();
	const std::size_t slash = self.rfind(L'\\');
	if (slash == std::wstring::npos) return launchers;
	const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (snapshot == INVALID_HANDLE_VALUE) return launchers;
	PROCESSENTRY32W entry{};
	entry.dwSize = sizeof entry;
	for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
		if (entry.th32ProcessID == GetCurrentProcessId() || _wcsicmp(entry.szExeFile, self.c_str() + slash + 1) != 0) continue;
		const HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
		if (!process) continue;
		wchar_t image[MAX_PATH] = {};
		DWORD size = MAX_PATH;
		if (QueryFullProcessImageNameW(process, 0, image, &size) && _wcsicmp(image, self.c_str()) == 0) launchers.push_back(process);
		else CloseHandle(process);
	}
	CloseHandle(snapshot);
	return launchers;
}

// The game that asked for the window, then the launcher that started it: each ended, or its wait run out (the window then
// opens anyway, and the install refuses while the game still runs).
void WaitForTheGame(DWORD gamePid, const Log& log) {
	if (const HANDLE game = OpenProcess(SYNCHRONIZE, FALSE, gamePid)) {
		if (WaitForSingleObject(game, kGameWait) != WAIT_OBJECT_0) log("updates: the game is still running after 30 s");
		CloseHandle(game);
	}
	const std::vector<HANDLE> launchers = OtherLaunchersHere();
	if (launchers.empty()) return;
	if (WaitForMultipleObjects(static_cast<DWORD>(launchers.size()), launchers.data(), TRUE, kLauncherWait) != WAIT_OBJECT_0)
		log("updates: the launcher that started the game is still running after 30 s");
	for (const HANDLE launcher : launchers) CloseHandle(launcher);
}

// Why the window opened after an install that failed, the update log's name in it replaced by its real place (under Wine
// its Linux path too). The library's WithUpdateLogLocation does this for SF4 Ember's log name only.
std::string InstallFailed() {
	std::string text = sf4e::loc::T("launcher.update_failed");
	const std::string named = "%TEMP%\\" + sf4e::platform::WideToUtf8(ember::Product().updateLog);
	const std::string location = sf4e::launcher::UpdateLogLocation();
	if (const std::size_t at = text.find(named); at != std::string::npos && !location.empty()) text.replace(at, named.size(), location);
	return text;
}

} // namespace

std::optional<int> OpenUpdates(const Request& request, const Log& log) {
	if (sf4e::loc::ValidPreference(request.locale)) sf4e::loc::SetActive(sf4e::platform::ResolveUiLocale(request.locale));
	const std::optional<sf4e::launcher::InstallOffer> offer = sf4e::launcher::ParseInstallOffer(request.offer);
	if (!request.offer.empty())
		log(offer ? "updates: started with the update the player accepted in the game, " + offer->tag : "updates: ignored an update offer that is not valid");
	if (request.waitPid) WaitForTheGame(request.waitPid, log);
	std::wstring noFolder; // the Updates window shows no game folder
	const bool start = sf4e::ui::RunRecovery(request.failed ? InstallFailed() : std::string(), noFolder, true, {}, sf4e::ui::Tone::Error,
		true, std::nullopt, offer);
	log(start ? "updates: the player chose Start" : "updates: the window closed");
	if (start) return std::nullopt;
	return 0;
}

std::optional<int> FinishInterruptedUpdate(const Log& log) {
	using sf4e::launcher::PendingRecovery;
	switch (sf4e::launcher::StartPendingUpdateRecovery(GetCurrentProcessId())) {
	case PendingRecovery::None: return std::nullopt;
	case PendingRecovery::Started:
		log("updates: an update stopped part way; Updater.exe finishes it and starts the launcher again");
		return 0;
	case PendingRecovery::Failed: break;
	}
	log("updates: an update stopped part way and Updater.exe could not be started; no game starts on its files");
	std::wstring noFolder;
	sf4e::ui::RunRecovery(InstallFailed(), noFolder, true);
	return 1;
}

} // namespace sfxte::launcherupdates
