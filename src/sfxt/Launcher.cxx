// SFxT netplay launcher: starts SFTK.exe with SfxtSidecar.dll injected from this folder, so nothing
// is put in the game's folder. The game is the copy the player chose (GameChoice.hxx): on the launcher's folder page
// (src/ember/SfxtLauncherWindow, docs/design/EMBER_LAUNCHER.md) the first time, remembered in Ember's settings, or the
// one --game names for one start; never a Steam library's or a registry key's. Before each start the folder is checked
// (GameCheck.hxx), and whatever stops a start (the folder, Windows, the sidecar's word, StartSignal.hxx) opens the
// problem page with Try again and Choose another folder. Only the Community Complete PC Fix copy plays (Kate,
// 2026-12-04): it imports no steam_api.dll, so nothing here names a Steam app or waits for Steam. SfxtSidecar.dll and
// GGPO.dll sit beside this launcher; several instances run at once on the test PC, each from its own copy (--game).
//
// Ember keeps its own save (FirstStart.hxx, Documents.hxx): before the first start the player is asked once whether to
// copy the save they have. The game's language is Ember's own language.cfg, served from the overlay (VoiceLanguage.hxx).
//
// Before the start it lines the game data up with the Ember SFxT Patch (patch\manifest.json beside it,
// docs/design/patch/EMBER_PATCH.md): a quick check, and when files differ, the overlay (patch\overlay)
// is built from the player's own files and the reference folder named once with --patch-reference. The
// sidecar serves it; the game folder is never written.
//
// The game gets Ember's xlive.dll (beside this launcher) in place of the one in its folder: it is started suspended,
// its xlive.dll import is pointed at ours (XliveRedirect.hxx), then it runs. SFXT_XLIVE=game keeps the game's own.
//
// Ember belongs in a folder of its own. Started from inside the game folder it says so; started from elsewhere, it moves
// Ember's files it finds in the game folder (an old drop-in or an Ember unpacked there, LeftOvers.hxx) into
// <game>\ember-old-<date>\, so the old copy cannot start again or lend the game its DLLs (B163).
//
// The log is <data dir>\sfxt-launcher.log (SFXT_DATA_DIR, else %APPDATA%\sfxt, as the sidecar's and xlive's).
//
// Fast boot (FAST_BOOT.md, default on): the game goes straight to the main menu. --fast-boot on|off saves the player's
// choice as SFXT_FAST_BOOT=1|0 in sfxt.env beside the launcher, for this start and the next ones.
//
// Updates (src/ember/SfxtLauncherUpdates.hxx, docs/design/SFXT_UPDATER.md): the game's Update now and Updater.exe start the
// launcher with the library's update options, which open Ember's Updates window before anything else; before each start an
// update that stopped part way is finished or undone.
//
// SfxtLauncher.exe [--game <folder>|<SFTK.exe> [--remember-game]] [--choose-game] [--patch-reference <folder>] [--no-patch]
//                  [--fast-boot on|off] [--render-page <page> <png>]
//                  [--updates [--update-error] [--locale <tag>] [--install-offer <channel> <tag> <sha256>] [--wait-pid <id>]]
//   --remember-game  keeps the --game folder as the player's choice (without it --game is for this start only)
//   --choose-game    opens the folder page first, to change the remembered folder
//   --render-page    draws one of the launcher's pages into a PNG and ends (docs/guides/DEV_SWITCHES.md)
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <share.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <detours/detours.h>

#include <nlohmann/json.hpp>

#include "DataDir.hxx"
#include "OneGame.hxx"
#include "XliveRedirect.hxx"
#include "FastBoot.hxx"
#include "Documents.hxx"
#include "FirstStart.hxx"
#include "GameCheck.hxx"
#include "GameChoice.hxx"
#include "LauncherLinks.hxx"
#include "LeftOvers.hxx"
#include "../xlive/include/VersionResource.hxx"
#include "StartSignal.hxx"
#include "LauncherSettings.hxx"
#include "net/GameLanguage.hxx"
#include "net/VoiceLanguage.hxx"
#include "patch/Patch.hxx"
#include "DropInCore.hxx"
#include "ember/SfxtBackdrop.hxx"
#include "ember/SfxtLauncherUpdates.hxx"
#include "ember/SfxtLauncherWindow.hxx"
#include "common/ReleaseVersion.hxx"
#include "netplay/SettingsStore.hxx"
#include "platform/DesyncCourier.hxx"
#include "platform/LaunchLink.hxx"
#include "platform/LinkScheme.hxx"
#include "platform/MovieFrameService.hxx"
#include "platform/ReportsDefault.hxx"
#include "platform/VideoLinkServe.hxx"

#include "Version.hxx"
#include <memory>

namespace {

namespace gc = sfxt::gamecheck;
namespace window = sfxte::launcherwindow;
namespace launcherupdates = sfxte::launcherupdates;
constexpr const wchar_t* kGameExe = sfxt::gamechoice::kGameExe;

FILE* g_log;
std::wstring g_dataDir;

// The desync courier's thread logs too, so a line is written whole.
void Log(const wchar_t* format, ...) {
	if (!g_log) return;
	_lock_file(g_log);
	va_list args;
	va_start(args, format);
	vfwprintf(g_log, format, args);
	va_end(args);
	fputwc(L'\n', g_log);
	fflush(g_log);
	_unlock_file(g_log);
}

void Fail(const std::wstring& text) {
	Log(L"%s", text.c_str());
	MessageBoxW(nullptr, text.c_str(), L"SFxT Ember", MB_ICONERROR | MB_OK);
}

bool Exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

std::wstring Widen(const std::string& text) {
	std::wstring wide(MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), &wide[0], int(wide.size()));
	return wide;
}

std::string ReadText(const std::wstring& path) {
	std::ifstream file(path, std::ios::binary);
	std::stringstream text;
	text << file.rdbuf();
	return text.str();
}

bool IsFolder(const std::wstring& path) {
	const DWORD attributes = GetFileAttributesW(path.c_str());
	return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

// Ember's settings beside the launcher (LauncherSettings.hxx; the library's SettingsStore, ProductIdentity
// settingsBesideModule), read once and written whole when one of them changes.
namespace settings = sfxt::launchersettings;

settings::Settings LoadSettings() {
	nlohmann::json values = nlohmann::json::object();
	std::string error;
	if (!sf4e::netplay::SettingsStore(sf4e::netplay::SettingsStore::DefaultDirectory()).LoadLauncher(values, error))
		Log(L"settings: %hs", error.c_str());
	return settings::FromJson(values);
}

void SaveSettings(const settings::Settings& values) {
	std::string error;
	if (sf4e::netplay::SettingsStore(sf4e::netplay::SettingsStore::DefaultDirectory()).SaveLauncher(settings::ToJson(values), error))
		Log(L"settings: game %hs, save question %hs", values.gameDirectory.c_str(),
		    settings::kSaveQuestionWords[static_cast<int>(values.saveQuestion)]);
	else
		Log(L"settings: not saved (%hs)", error.c_str());
}

// The folder check (GameCheck.hxx 4C rows 1 to 4): what the folder holds, and which SFTK.exe and data, by the patch
// manifest (`m`, null without one: every SFTK.exe and data then pass, and the sidecar still knows the builds).
gc::Finding CheckFolder(const std::wstring& folder, const sfxt::patch::Manifest* m) {
	namespace patch = sfxt::patch;
	gc::FolderFacts f;
	f.exists = !folder.empty() && IsFolder(folder);
	f.exe = f.exists && Exists(folder + L"\\" + kGameExe);
	f.data = f.exe && std::all_of(std::begin(gc::kDataFolders), std::end(gc::kDataFolders),
	                              [&](const wchar_t* data) { return IsFolder(folder + L"\\" + data); });
	if (f.data && m) {
		const patch::Exe* exe = m->FindExe(patch::Sha256File(folder + L"\\" + kGameExe));
		f.build = gc::BuildOf(exe != nullptr, exe && exe->supported, exe ? exe->build : std::string());
		const std::string release = patch::Release(*m, patch::FolderResolver(folder));
		f.release = release == m->target ? gc::DataRelease::Target : m->Outdated(release) ? gc::DataRelease::Outdated : gc::DataRelease::Other;
	}
	const gc::Finding finding{gc::Judge(f), {}};
	Log(L"game folder %s: %hs", folder.c_str(), gc::Name(finding.check));
	return finding;
}

// 4C row 6: Ember's data folder and its Documents (the save) can be written, with room for a save; else the folder that
// cannot, as the words name it.
std::string NotWritable(const std::wstring& dataDir, const std::wstring& documents) {
	constexpr ULONGLONG kRoom = 100ull << 20;
	for (const std::wstring& folder : {dataDir, documents}) {
		if (folder.empty()) continue;
		std::error_code ec;
		std::filesystem::create_directories(folder, ec);
		const std::wstring probe = folder + L"\\sfxt-write-check.tmp";
		const bool wrote = sfxt::patch::WriteFileAtomic(probe, {'o', 'k'});
		DeleteFileW(probe.c_str());
		ULARGE_INTEGER room{};
		if (!wrote || !GetDiskFreeSpaceExW(folder.c_str(), &room, nullptr, nullptr) || room.QuadPart < kRoom) return sfxt::patch::Narrow(folder);
	}
	return {};
}

// When a save was last written, as the player reads dates ("Wednesday, 3 December 2026, 21:40").
std::string SavedOnText(std::filesystem::file_time_type written) {
	// The library's file clock counts FILETIME's ticks (100 ns since 1601).
	const auto ticks = static_cast<unsigned long long>(written.time_since_epoch().count());
	const FILETIME utc{static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32)};
	SYSTEMTIME universal{}, local{};
	wchar_t date[80] = {}, time[32] = {};
	if (!FileTimeToSystemTime(&utc, &universal) || !SystemTimeToTzSpecificLocalTime(nullptr, &universal, &local) ||
	    !GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_LONGDATE, &local, nullptr, date, 80, nullptr) ||
	    !GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &local, nullptr, time, 32))
		return "an earlier day";
	return sfxt::patch::Narrow(std::wstring(date) + L", " + time);
}

// Ember's own save (FirstStart.hxx): while the question was never answered and the player has a save in their Documents,
// the save page asks whether to copy it, also when Ember made a save of its own meanwhile (a drop-in start, a start whose
// window could not open; Copy keeps that one beside). A copy that fails asks again with the reason. The answer is kept.
// False when the player closed the window (nothing starts).
bool SettleSave(window::Window& pages, const std::wstring& emberDocuments, settings::Settings& kept) {
	namespace first = sfxt::firststart;
	if (emberDocuments.empty() || kept.saveQuestion != settings::SaveQuestion::Unasked) return true;
	wchar_t personal[MAX_PATH] = {};
	if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, personal))) return true;
	const first::ExistingSave save = first::NewestSave(personal);
	if (save.folder.empty()) return true; // nothing to ask about: the game makes Ember's save at its first start
	window::SaveQuestion question{SavedOnText(save.written), {}};
	for (;;) {
		switch (pages.AskSaveCopy(question)) {
		case window::SaveAnswer::Copy: {
			std::error_code failure;
			if (!first::CopySave(save, personal, emberDocuments, failure)) {
				Log(L"save: %s could not be copied (%hs)", save.folder.c_str(), failure.message().c_str());
				question.failure = failure.message();
				continue;
			}
			Log(L"save: %s copied into %s (the original kept)", save.folder.c_str(), emberDocuments.c_str());
			kept.saveQuestion = settings::SaveQuestion::Copied;
			SaveSettings(kept);
			return true;
		}
		case window::SaveAnswer::StartFresh:
			Log(L"save: Ember's own, started fresh");
			kept.saveQuestion = settings::SaveQuestion::StartedFresh;
			SaveSettings(kept);
			return true;
		case window::SaveAnswer::Unavailable: return true; // still unasked: asked at the next start
		case window::SaveAnswer::Close: return false;
		}
	}
}

// Ember's own language.cfg (VoiceLanguage.hxx), written once into the overlay folder from the game's choice as it stands.
void SeedLanguageFile(const std::wstring& game, const std::wstring& overlay) {
	namespace patch = sfxt::patch;
	const std::wstring file = overlay + L"\\" + sfxt::net::kLanguageFile;
	if (patch::FileSize(file) >= 0) return;
	const sfxt::net::LanguageSources sources = sfxt::net::ReadLanguageSources(game);
	const std::string seeded = sfxt::net::SeedLanguage(sources.Cfg(), sources.Registry());
	if (patch::MakeDirectories(overlay) && patch::WriteFileAtomic(file, std::vector<uint8_t>(seeded.begin(), seeded.end())))
		Log(L"language: %hs, Ember's own language.cfg (from the game's %hs)", seeded.c_str(),
		    sources.cfg ? "language.cfg" : sources.registry ? "registry value" : "default");
	else
		Log(L"language: %s could not be written", file.c_str());
}
// The Ember SFxT Patch: check the game data (as the game will read it, overlay applied) and build what is
// missing into the overlay. Logged; a game that still differs starts all the same (the room tells). An earlier
// release of the target (Complete PC Fix v1.1, the manifest's outdated sources) gets no overlay: it plays its own data
// offline (the folder check's OkOffline told the player).
void LinePatch(const std::wstring& game, const std::wstring& self, std::wstring reference) {
	namespace patch = sfxt::patch;
	const std::wstring package = self + L"patch", overlay = package + L"\\overlay";
	patch::Manifest m;
	std::string error;
	if (!patch::LoadManifest(package + L"\\manifest.json", m, error)) return Log(L"patch: no manifest (%hs)", error.c_str());
	SetEnvironmentVariableW(L"SFXT_PATCH_OVERLAY", overlay.c_str());
	const std::string target = m.Name(m.target);
	if (!reference.empty()) { // remembered for the next starts, when it holds the target's data
		const std::string release = patch::Release(m, patch::FolderResolver(reference));
		if (release == m.target) {
			const std::string r = patch::Narrow(reference) + "\n";
			patch::WriteFileAtomic(package + L"\\reference.txt", std::vector<uint8_t>(r.begin(), r.end()));
		} else {
			Log(L"patch: --patch-reference %s holds %hs data, not %hs: not remembered", reference.c_str(),
			    release.empty() ? "unknown" : m.Name(release).c_str(), target.c_str());
		}
	} else {
		std::vector<uint8_t> saved;
		if (patch::ReadFile(package + L"\\reference.txt", saved)) reference = patch::Widen(std::string(saved.begin(), saved.end()));
		while (!reference.empty() && (reference.back() == L'\n' || reference.back() == L'\r')) reference.pop_back();
		// An E1 reference (a Complete PC Fix v1.1 folder) lends nothing under E2: forgotten, and the player told once (the
		// file is gone after). Any other result keeps it: a v1.2 folder on a drive that is not there now reads as no data.
		if (const std::string note = reference.empty() ? std::string() : patch::StaleReferenceNote(m, reference); !note.empty()) {
			Log(L"patch: remembered reference %s holds %hs data: forgotten", reference.c_str(),
			    m.Name(patch::Release(m, patch::FolderResolver(reference))).c_str());
			DeleteFileW((package + L"\\reference.txt").c_str());
			MessageBoxW(nullptr, (Widen(note) + L".").c_str(), L"SFxT Ember", MB_ICONWARNING | MB_OK);
			reference.clear();
		}
	}
	patch::Detection d = patch::Detect(game, overlay, m, true);
	Log(L"patch: SFTK.exe %hs (%hs), data %hs, %zu/%zu files lined up with %hs %hs", d.exeSha.substr(0, 8).c_str(), d.exeName.c_str(),
	    d.data.c_str(), d.linedUp, d.files, m.id.c_str(), m.version.c_str());
	// An earlier release of the target (v1.1) plays its own data offline: the folder check told the player (OkOffline).
	if (const std::string release = patch::Release(m, patch::FolderResolver(game)); m.Outdated(release)) {
		Log(L"patch: %hs: its own data, offline", m.Name(release).c_str());
		patch::WriteOverlayIndex(overlay, m, {}); // nothing served: the game reads its own files
		return;
	}
	if (d.failing.empty()) return Log(L"patch: %hs: %zu/%zu files lined up", target.c_str(), d.linedUp, d.files);
	const patch::BuildResult r = patch::BuildOverlay(game, overlay, reference, package, m, true, true, [](const std::string& s) { Log(L"patch: %hs", s.c_str()); });
	Log(L"patch: overlay built: game has %zu, kept %zu, copied %zu, patched %zu, from reference %zu, missing %zu", r.have, r.kept, r.copied,
	    r.patched, r.fromReference, r.missing);
	if (r.missing) Log(L"patch: %zu files missing (first %hs): start with --patch-reference <a %hs folder>", r.missing,
	                   r.missingPaths.empty() ? "" : r.missingPaths[0].c_str(), target.c_str());
	else Log(L"patch: %hs: lined up with the overlay", target.c_str());
}

std::wstring Environment(const wchar_t* name) {
	wchar_t value[MAX_PATH];
	const DWORD n = GetEnvironmentVariableW(name, value, MAX_PATH);
	return n && n < MAX_PATH ? std::wstring(value, n) : std::wstring();
}

// sfxt.env beside the launcher: KEY=VALUE lines set before the game starts, for machines where a launch line can't
// carry them (a Steam shortcut on the Deck, the e2e harness's instances). It is applied first, so it can name the data
// dir, and so the launcher's own SFXT_PATCH_OVERLAY takes precedence over it; PATH is
// prepended to, not replaced.
void ReadEnvFile(const std::wstring& self) {
	FILE* f = _wfopen((self + L"sfxt.env").c_str(), L"r");
	if (!f) return;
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

// The launcher's log, in the data dir the sidecar and xlive use (BUILD_PLAN I11, DataDir.hxx).
void OpenLog() {
	const std::wstring dir = g_dataDir = xlive::DataDirFromEnvironment();
	if (dir.empty()) return;
	g_log = _wfsopen(xlive::DataFile(dir, L"sfxt-launcher.log").c_str(), L"w", _SH_DENYWR); // readable while it runs
}


// Ember's files at the game folder's root (LeftOvers.hxx) go into <game>\ember-old-<date>\: the same volume, so a
// rename, and the player can take them back. A portable drop-in (ember.ini naming an Ember folder outside the game
// folder) keeps its xlive.dll and ember.ini. Only files move; folders (XLiveLessNess\dlc, an Ember patch or dlc folder)
// stay as they are.
void MoveLeftOvers(const std::wstring& game) {
	namespace lo = sfxt::leftovers;
	std::vector<lo::File> files;
	std::error_code ec;
	for (std::filesystem::directory_iterator it(game, ec), end; !ec && it != end; it.increment(ec)) {
		if (!it->is_regular_file(ec)) continue;
		lo::File f{it->path().filename().wstring(), xlive::version_resource::Read(it->path().wstring(), L"ProductName")};
		if (lo::SameName(f.name, lo::kXlive)) f.emberNetExport = ReadText(it->path().wstring()).find("EmberNet_Version") != std::string::npos;
		files.push_back(f);
	}
	bool dropIn = false;
	const std::wstring ini = game + L"\\" + lo::kIni;
	if (Exists(ini)) {
		const std::wstring ember = xlive::dropin::ResolveEmberDir(game, xlive::dropin::ParseIni(ReadText(ini)).emberDir);
		dropIn = !ember.empty() && !sfxt::patch::Inside(game, ember) && Exists(ember + L"\\" + lo::kSidecar);
		if (dropIn) Log(L"left-overs: ember.ini names %s (the portable drop-in start): its xlive.dll and ember.ini stay", ember.c_str());
	}
	const lo::Moves moves = lo::ToMove(files, dropIn);
	if (moves.files.empty() && moves.sidecars.empty()) return;
	SYSTEMTIME t;
	GetLocalTime(&t);
	wchar_t folder[48];
	swprintf_s(folder, L"ember-old-%04u%02u%02u-%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
	const std::wstring backup = game + L"\\" + folder;
	DWORD error = CreateDirectoryW(backup.c_str(), nullptr) ? 0 : GetLastError();
	if (error == ERROR_ALREADY_EXISTS) error = 0;
	std::wstring moved, kept;
	std::vector<std::wstring> root; // the names left at the root
	for (const lo::File& f : files) root.push_back(f.name);
	bool xliveMoved = false;
	bool sharedKept = false; // a shared-name DLL stayed: so does the sidecar that marks it Ember's
	auto keep = [&](const std::wstring& name, const std::wstring& why) {
		Log(L"left-overs: Ember's %s stays in the game folder (%s)", name.c_str(), why.c_str());
		kept += L"\n    " + name + L" (" + why + L")";
		sharedKept |= lo::IsShared(name);
	};
	auto move = [&](const std::wstring& name) {
		const DWORD why = error ? error : MoveFileExW((game + L"\\" + name).c_str(), (backup + L"\\" + name).c_str(), 0) ? 0 : GetLastError();
		if (why) return keep(name, L"error " + std::to_wstring(why));
		Log(L"left-overs: Ember's %s moved from the game folder to %s", name.c_str(), backup.c_str());
		moved += L"\n    " + name;
		root.erase(std::find(root.begin(), root.end(), name));
		xliveMoved |= lo::SameName(name, lo::kXlive);
	};
	for (const std::wstring& name : moves.files) move(name);
	for (const std::wstring& name : moves.sidecars) {
		if (sharedKept) keep(name, L"kept, as a DLL it ships with could not be moved");
		else move(name);
	}
	if (moved.empty()) RemoveDirectoryW(backup.c_str()); // nothing went in (an older one of the same second keeps its files)
	// SFTK.exe started by itself (Steam's Play) needs an xlive.dll: the install's own goes back, as -Uninstall does.
	std::wstring restored;
	if (const std::wstring own = lo::XliveToRestore(root, xliveMoved); !own.empty()) {
		const bool ok = MoveFileExW((game + L"\\" + own).c_str(), (game + L"\\" + lo::kXlive).c_str(), 0);
		Log(ok ? L"left-overs: %s renamed back to xlive.dll" : L"left-overs: %s could not be renamed back to xlive.dll (error %lu)", own.c_str(),
		    GetLastError());
		if (ok) restored = own;
	}
	const bool noXlive = xliveMoved && restored.empty();
	std::wstring text = L"The game folder had files of an older SFxT Ember (" + game + L"). Started, they run the old version, which "
	                    L"cannot join the current rooms.";
	if (!moved.empty()) text += L"\n\nMoved to " + backup + L":" + moved;
	if (!kept.empty()) text += L"\n\nCould not be moved; close the game and delete them by hand:" + kept;
	if (!restored.empty()) text += L"\n\nThe game's own xlive.dll, kept as " + restored + L", is xlive.dll again.";
	if (noXlive) text += L"\n\nThe game folder has no xlive.dll now, and the game needs one to start by itself: start it through SFxT "
	                     L"Ember, or reinstall XLiveLessNess from its own package to play without Ember.";
	text += L"\n\nFrom now on start the game with this SFxT Ember only, and never copy Ember into the game folder.";
	MessageBoxW(nullptr, text.c_str(), L"SFxT Ember", (kept.empty() ? MB_ICONINFORMATION : MB_ICONWARNING) | MB_OK);
}

// What every start shares: this launcher's folder, the data dir, the sidecar copy to inject, the xlive.dll the game gets
// (none: the game folder's own, ChooseXlive) and the patch's choices.
struct Launch {
	std::wstring self, dataDir, reference;
	std::optional<std::wstring> xlive;
	std::string sidecar; // ANSI, as Detours takes it
	bool usePatch = true;
};

// Which xlive.dll the game gets: Ember's beside this launcher. Ember's answers all 114 ordinals itself and loads no other
// DLL (BUILD_PLAN D23, COMPAT), so the game folder needs nothing of ours and its own xlive.dll (XLiveLessNess on the
// Community Fix) is never loaded. XLiveLessNess loads its modules, and the SFxT one rewrites the game's code (item 27:
// every field copy whose room battles parted at checkpoint 30 ran it), so a missing Ember xlive.dll stops the start
// (false, the player told) rather than fall back to it. SFXT_XLIVE=game is a developer's way back to it (none).
bool ChooseXlive(Launch& launch) {
	if (!_wcsicmp(Environment(L"SFXT_XLIVE").c_str(), L"game")) {
		Log(L"xlive: the game's own (SFXT_XLIVE=game)");
		launch.xlive.reset();
		return true;
	}
	const std::wstring ember = launch.self + L"xlive.dll";
	if (!Exists(ember)) {
		Fail(L"xlive.dll is missing beside the launcher (" + launch.self +
		     L"). Without it the game would start on its own xlive.dll, which cannot play Ember's rooms. Reinstall SFxT Ember, "
		     L"and if an antivirus removed the file, allow it there.");
		return false;
	}
	Log(L"xlive: Ember's, complete (all 114 ordinals; no compat stub, no XLiveLessNess)");
	launch.xlive = ember;
	return true;
}

// How a start ended: the result that stopped it, or Ok with the game's exit code once it ended.
struct Outcome {
	gc::Finding finding;
	DWORD exitCode = 0;
};

// How long the launcher waits for the sidecar's word (StartSignal.hxx) before it takes the start as made.
constexpr DWORD kWordWaitMs = 120000;
// As the game ends, how long the launcher waits for the desync courier's last look (a report written just before).
constexpr std::chrono::milliseconds kLastReportsWait{15000};

// The menu backdrop's movie frames, decoded here on the game's request and never in the game, for as long as `service`
// lasts (SfxtBackdrop.hxx, docs/design/EMBER_BACKDROP.md). Without it the backdrop shows the game's stills.
void ServeMovieFrames(sf4e::platform::movie_frames::MovieFrameService& service, DWORD pid, const std::wstring& dir) {
	if (!service.Start(pid, dir, sfxte::backdrop::Catalog().frames, [](const std::string& line) { Log(L"%hs", line.c_str()); }))
		Log(L"movie frames: the mailbox could not be made; the backdrop shows the game's stills");
}

// One start of the game from `dir` (its check passed): Ember's left-overs moved, the data lined up and the language
// served, then the game started with the sidecar and Ember's xlive, and watched until the sidecar's word or its end.
Outcome PlayFrom(const std::wstring& dir, const Launch& launch) {
	namespace signal = sfxt::startsignal;
	const std::wstring exe = dir + L"\\" + kGameExe;
	const bool inside = sfxt::patch::Inside(dir, launch.self);
	if (inside) {
		const std::wstring text = L"SFxT Ember is inside the game folder (" + launch.self + L"). Move the SFxT Ember folder out of the game "
		                          L"folder, to a folder of its own, and start it from there. The game starts now as it is.";
		Log(L"left-overs: %s", text.c_str());
		MessageBoxW(nullptr, text.c_str(), L"SFxT Ember", MB_ICONWARNING | MB_OK);
	}
	if (!inside && !sfxt::patch::Inside(launch.self, dir)) MoveLeftOvers(dir); // "starts as it is": nothing moves then
	if (launch.usePatch) LinePatch(dir, launch.self, launch.reference);
	SeedLanguageFile(dir, launch.self + L"patch\\overlay");
	Log(L"game %s", exe.c_str());
	std::wstring cmd = L"\"" + exe + L"\"";
	STARTUPINFOW si{sizeof(si)};
	PROCESS_INFORMATION pi{};
	LPCSTR dlls[] = {launch.sidecar.c_str()};
	const DWORD flags = CREATE_DEFAULT_ERROR_MODE | (launch.xlive ? CREATE_SUSPENDED : 0);
	if (!DetourCreateProcessWithDllsW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, flags, nullptr, dir.c_str(), &si, &pi, 1, dlls, nullptr)) {
		const DWORD error = GetLastError();
		Log(L"could not start the game (error %lu)", error);
		return {{gc::GameCheck::WontStart, "Windows error " + std::to_string(error)}};
	}
	if (launch.xlive) {
		std::wstring why;
		if (!sfxt::launcher::RedirectImport(pi.hProcess, "xlive.dll", *launch.xlive, why)) {
			TerminateProcess(pi.hProcess, 1);
			CloseHandle(pi.hThread);
			CloseHandle(pi.hProcess);
			Log(L"could not give the game Ember's xlive.dll: %s", why.c_str());
			return {{gc::GameCheck::WontStart, "SFxT Ember's xlive.dll could not be given to it: " + sfxt::patch::Narrow(why)}};
		}
		Log(L"xlive: Ember's %s", launch.xlive->c_str());
		ResumeThread(pi.hThread);
	}
	Log(L"started %lu", pi.dwProcessId);
	CloseHandle(pi.hThread);
	sf4e::platform::movie_frames::MovieFrameService movieFrames;
	ServeMovieFrames(movieFrames, pi.dwProcessId, dir);
	const auto ended = [&](gc::Finding finding) {
		DWORD code = 0;
		GetExitCodeProcess(pi.hProcess, &code);
		CloseHandle(pi.hProcess);
		Log(L"game ended (%lu): %hs", code, gc::Name(finding.check));
		if (finding.check == gc::GameCheck::ExitedEarly) finding.detail = gc::ExitCodeText(code);
		return Outcome{finding, code};
	};
	// Until this process's word from the sidecar: a game it does not know is ended and the player told; one that ends first
	// did not start.
	for (const ULONGLONG since = GetTickCount64(); GetTickCount64() - since < kWordWaitMs;) {
		const bool gone = WaitForSingleObject(pi.hProcess, 250) == WAIT_OBJECT_0;
		const signal::Signal word = signal::Read(launch.dataDir, pi.dwProcessId);
		if (word == signal::Signal::Ready) break;
		if (word == signal::Signal::ExeUnknown || word == signal::Signal::HooksFailed) {
			Log(L"the sidecar's word: %hs; the game is ended", signal::Word(word));
			TerminateProcess(pi.hProcess, 1);
			WaitForSingleObject(pi.hProcess, 5000);
			return ended({gc::GameCheck::ExeChanged, {}});
		}
		if (gone) return ended({gc::GameCheck::ExitedEarly, {}});
	}
	Log(L"the sidecar's word: %hs", signal::Word(signal::Read(launch.dataDir, pi.dwProcessId)));
	// The launcher stays until the game ends, so a Steam shortcut to it shows the game as running.
	WaitForSingleObject(pi.hProcess, INFINITE);
	return ended({gc::GameCheck::Ok, {}});
}

// --render-page <page> <png> [--render-size <w>x<h>]: a page drawn into a PNG for the pictures of the design
// (docs/guides/DEV_SWITCHES.md). <page> is "folder" (the folder page on the --game folder, or the first start's with none),
// "change" (the folder page the player opened to change the folder), "save", "save-failed", or a result's name
// (GameCheck.hxx: its problem page about the --game folder). Returns the exit code.
int RenderPage(const std::string& page, const std::wstring& png, int width, int height, const std::wstring& folder, const window::CheckFolder& check) {
	window::Page drawn = window::Question{{gc::GameCheck::NoFolder, {}}, folder, folder.empty()};
	if (page == "change") drawn = window::Question{{gc::GameCheck::NoFolder, {}}, folder, false};
	else if (page == "save" || page == "save-failed")
		drawn = window::SaveQuestion{"Wednesday, 3 December 2026, 21:40", page == "save" ? "" : "Access is denied"};
	else if (page != "folder") {
		const std::optional<gc::GameCheck> result = gc::Parse(page);
		if (!result) {
			Log(L"--render-page %hs: no such page", page.c_str());
			return 2;
		}
		const std::pair<gc::GameCheck, const char*> samples[] = {{gc::GameCheck::WontStart, "Windows error 740"},
		                                                         {gc::GameCheck::ExitedEarly, "0xC0000135"},
		                                                         {gc::GameCheck::CannotWrite, "C:\\Program Files\\SFxT Ember"}};
		gc::Finding finding{*result, {}};
		for (const auto& [kind, detail] : samples)
			if (kind == finding.check) finding.detail = detail;
		drawn = window::Question{finding, folder};
	}
	const bool written = window::RenderPage(drawn, check, width, height, png);
	Log(written ? L"--render-page %hs: %s" : L"--render-page %hs: %s not written", page.c_str(), png.c_str());
	return written ? 0 : 1;
}

// What must hold before a start from `folder`, in order, each a question for the player when it does not: the folder
// check, the offline note for a v1.1 copy (at every start, unless a page this start already told it: a v1.1 copy meets
// only other v1.1 copies online, so a player who missed the note once sees nothing but "different version" in a room),
// and Ember's folders writable.
std::optional<window::Question> Preflight(const std::wstring& folder, const window::CheckFolder& check, const std::wstring& toldOffline,
                                          const Launch& launch, const std::wstring& documents) {
	const gc::Finding finding = check(folder);
	if (!gc::Playable(finding.check)) return window::Question{finding, folder};
	if (finding.check == gc::GameCheck::OkOffline && toldOffline != folder) return window::Question{finding, folder};
	if (const std::string where = NotWritable(launch.dataDir, documents); !where.empty())
		return window::Question{{gc::GameCheck::CannotWrite, where}, folder};
	return std::nullopt;
}

namespace desync = sf4e::reports::desync;

// A link from the browser (ember-sfxt://...) in `uri`, which is wiped: never logged but by its kind, as SF4 Ember's
// launcher does.
sf4e::launch_link::Link ReadLaunchLink(std::string& uri) {
	const sf4e::launch_link::Link link = sfxt::launcherlinks::Read(uri);
	if (!uri.empty() && sf4e::launch_link::Empty(link))
		Log(L"ignored a link that is not an SFxT Ember room, tournament match, public room or Discord connect link");
	SecureZeroMemory(uri.data(), uri.size());
	return link;
}

// One game per player (OneGame.hxx), before anything of a game folder is touched: the exit code when this launcher stops
// here (0: its link went to the running game, which asks the player before it acts on it; 1: the game already runs),
// nothing when this start goes on. Test copies (`severalGames`) claim nothing.
std::optional<int> ClaimTheGame(const sf4e::launch_link::Link& link, bool severalGames) {
	if (severalGames || xlive::ClaimOneGame()) return std::nullopt;
	const DWORD other = xlive::OtherProcessNamed(kGameExe, GetCurrentProcessId());
	Log(L"already running: %s (process %lu, 0: still being started); not started again", kGameExe, other);
	if (const char* handedOver = sf4e::platform::DeliverLaunchLink(link)) {
		Log(L"handed the %hs to the running game", handedOver);
		sfxt::launcherlinks::FocusGame(other);
		return 0;
	}
	MessageBoxW(nullptr, xlive::AlreadyRunningText(kGameExe, other).c_str(), L"SFxT Ember", MB_ICONWARNING | MB_OK);
	return 1;
}

// The browser's links open this launcher from now on (not for the test copies that run several at once), and the one
// that started this start reaches the game through its environment, which the runtime takes once (TakeLaunchLink).
void PassOnLaunchLink(const sf4e::launch_link::Link& link, bool severalGames) {
	if (!severalGames) sf4e::platform::RegisterJoinScheme();
	sf4e::platform::PassLaunchLink(link);
	if (!sf4e::launch_link::Empty(link)) Log(L"started with a %hs", sf4e::launch_link::Describe(link));
}

// The desync courier's setup (the library's DesyncCourier, docs/design/DESYNC_REPORTS.md in the library): the reports the
// game writes down go out from here; problem reports are on unless the player turned them off. Nothing without a
// settings folder, and nothing from a developer build (SFXT_LAB): its games are the lab's, never a player's report.
std::optional<desync::CourierSetup> ReportCourierSetup() {
#if SFXT_WITH_LAB
	Log(L"problem reports: a developer build (SFXT_LAB) sends none");
	return std::nullopt;
#else
	const std::wstring settingsDir = sf4e::netplay::SettingsStore::DefaultDirectory();
	if (settingsDir.empty()) return std::nullopt;
	if (!sf4e::reports::TurnReportsOnOnce(settingsDir, "sfxtProblemReportsOnByDefault"))
		Log(L"problem reports: SFxT Ember's default (on) could not be applied; the saved setting stays as it is");
	const char* channel = sf4e::reports::ReportChannel(sf4e::updates::ResolveUpdateChannel(std::nullopt, SFXT_EMBER_VERSION));
	return desync::IntakeSetup(settingsDir, channel, [](const std::string& line) { Log(L"%hs", line.c_str()); });
#endif
}

// One start (PlayFrom) with the courier sending during the game and, once it ends well, a last look for a desync written
// just before it closed; past the wait that report goes with the next launcher.
Outcome PlayWithReports(const std::wstring& dir, const Launch& launch, std::optional<desync::DesyncCourier>& courier) {
	if (courier) courier->Start();
	const Outcome outcome = PlayFrom(dir, launch);
	if (outcome.finding.check == gc::GameCheck::Ok && courier && !courier->Settle(kLastReportsWait))
		Log(L"desync report: the last look did not end in time; what waits goes next time");
	return outcome;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); // the window is sized for its display
	char dll[MAX_PATH];
	GetModuleFileNameA(nullptr, dll, MAX_PATH);
	strrchr(dll, '\\')[1] = '\0';
	wchar_t self[MAX_PATH];
	GetModuleFileNameW(nullptr, self, MAX_PATH);
	*(wcsrchr(self, L'\\') + 1) = L'\0';
	ReadEnvFile(self); // first: it may name the data dir
	int argc = 0;
	const std::unique_ptr<wchar_t*, decltype(&LocalFree)> arguments(CommandLineToArgvW(GetCommandLineW(), &argc), LocalFree);
	auto** argv = arguments.get();
	if (!argv) return 1;
	// The encoder process must not rotate the running launcher's log.
	if (argc == 3 && !wcscmp(argv[1], L"--encode-video")) return sf4e::platform::videolink::Serve(argv[2]);
	OpenLog();

	std::wstring named, renderPng;
	std::string renderPage, joinUri;
	int renderWidth = 940, renderHeight = 720;
	Launch launch{self, g_dataDir};
	bool rememberGame = false, chooseGame = false;
	launcherupdates::Request updates;
	const char* fastBoot = nullptr; // --fast-boot: "1" or "0" for sfxt.env
	for (int i = 1; i < argc; i++) {
		if (!wcscmp(argv[i], L"--patch-reference")) launch.reference = i + 1 < argc ? argv[++i] : L"";
		else if (!wcscmp(argv[i], L"--fast-boot")) {
			const wchar_t* value = i + 1 < argc ? argv[++i] : L"";
			if (!wcscmp(value, L"on")) fastBoot = "1";
			else if (!wcscmp(value, L"off")) fastBoot = "0";
			else Log(L"--fast-boot %s: expected on or off, setting left as it is", value);
		}
		else if (!wcscmp(argv[i], L"--no-patch")) launch.usePatch = false;
		else if (!wcscmp(argv[i], L"--remember-game")) rememberGame = true;
		else if (!wcscmp(argv[i], L"--choose-game")) chooseGame = true;
		else if (!wcscmp(argv[i], sfxt::launcherlinks::kJoinLinkOption)) joinUri = i + 1 < argc ? sfxt::patch::Narrow(argv[++i]) : std::string();
		else if (!wcscmp(argv[i], L"--render-page") && i + 2 < argc) renderPage = sfxt::patch::Narrow(argv[++i]), renderPng = argv[++i];
		else if (!wcscmp(argv[i], L"--render-size") && i + 1 < argc) swscanf_s(argv[++i], L"%dx%d", &renderWidth, &renderHeight);
		else if (!launcherupdates::ReadOption(argc, argv, i, updates)) named = wcscmp(argv[i], L"--game") ? argv[i] : i + 1 < argc ? argv[++i] : L"";
	}
	sfxt::patch::Manifest manifest;
	std::string manifestError;
	const bool haveManifest = sfxt::patch::LoadManifest(launch.self + L"patch\\manifest.json", manifest, manifestError);
	const window::CheckFolder check = [&](const std::wstring& folder) { return CheckFolder(folder, haveManifest ? &manifest : nullptr); };
	if (!renderPage.empty()) return RenderPage(renderPage, renderPng, renderWidth, renderHeight, sfxt::gamechoice::FolderOf(named), check);
	// What this launcher starts finds the package's libraries along the PATH it inherits, first of all: the game resolves
	// the sidecar's own imports (fmt, spdlog, zlib1) from its folder and PATH, not from the sidecar's, and Updater.exe runs
	// from a copy in %TEMP% (SfxtLauncherUpdates.hxx) and imports the Visual C++ runtime the package carries.
	std::string path = std::string(dll, strrchr(dll, '\\') - dll) + ";";
	if (const char* old = getenv("PATH")) path += old;
	SetEnvironmentVariableA("PATH", path.c_str());
	const launcherupdates::Log logLine = [](const std::string& line) { Log(L"%hs", line.c_str()); };
	// The Updates window comes first: the game that asked for it is still closing. Only Start goes on to a start.
	if (updates.open)
		if (const std::optional<int> ended = launcherupdates::OpenUpdates(updates, logLine)) return *ended;

	const sf4e::launch_link::Link link = ReadLaunchLink(joinUri);
	const bool severalGames = xlive::SeveralGamesMeant(Environment(L"SFXT_INSTANCE").c_str());
	if (const std::optional<int> stopped = ClaimTheGame(link, severalGames)) return *stopped;
	PassOnLaunchLink(link, severalGames);
	if (const std::optional<int> ended = launcherupdates::FinishInterruptedUpdate(logLine)) return *ended;
	char built[MAX_PATH];
	strcpy_s(built, dll);
	strcat_s(built, "SfxtSidecar.dll");
	if (GetFileAttributesA(built) == INVALID_FILE_ATTRIBUTES) {
		Fail(L"SfxtSidecar.dll is missing beside the launcher (" + launch.self + L"). Reinstall SFxT Ember.");
		return 1;
	}
	if (!ChooseXlive(launch)) return 1;
	// Inject a copy so a running game never locks the DLL the build writes.
	strcat_s(dll, "SfxtSidecar.run.dll");
	CopyFileA(built, dll, FALSE);
	launch.sidecar = dll;
	// I11: the game's sidecar is this launcher's, so an xlive.dll in a drop-in folder (ember.ini beside it) loads none.
	SetEnvironmentVariableW(L"SFXT_LAUNCHED", L"1");
	// I11: the DLC packs in Ember's own dlc folder win over the install's XLiveLessNess\dlc (Content.cxx), unless set.
	if (Environment(L"SFXT_DLC_DIR").empty()) SetEnvironmentVariableW(L"SFXT_DLC_DIR", (launch.self + L"dlc").c_str());
	if (fastBoot) {
		SetEnvironmentVariableA("SFXT_FAST_BOOT", fastBoot); // sfxt.env was read before the arguments
		const std::wstring env = launch.self + L"sfxt.env"; // the same file, by its wide name
		const std::string text = sfxt::fastboot::SetEnvValue(ReadText(env), "SFXT_FAST_BOOT", fastBoot);
		if (sfxt::patch::WriteFileAtomic(env, std::vector<uint8_t>(text.begin(), text.end()))) Log(L"fast boot %hs saved in sfxt.env", *fastBoot == '1' ? "on" : "off");
		else Log(L"fast boot: could not write %s", env.c_str());
	}
	std::optional<desync::DesyncCourier> courier;
	if (std::optional<desync::CourierSetup> setup = ReportCourierSetup()) courier.emplace(std::move(*setup));

	// The game folder (GameChoice.hxx): the one chosen before, or named for this start; the folder page when there is none
	// or the player asked to change it, the problem page whenever a preflight or a start fails (GameCheck.hxx).
	settings::Settings kept = LoadSettings();
	const sfxt::gamechoice::Choice choice = sfxt::gamechoice::Choose(named, rememberGame, sfxt::patch::Widen(kept.gameDirectory));
	if (choice.remember) {
		kept.gameDirectory = sfxt::patch::Narrow(choice.folder);
		SaveSettings(kept);
	}
	// Ember's own Documents, as the sidecar decides it (Documents.hxx); none: the player's own stay, and no save question.
	const std::wstring documents = sfxt::documents::UsableRoot(launch.dataDir, [](const std::wstring& root) {
		BOOL lossy = FALSE;
		return WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, root.c_str(), -1, nullptr, 0, nullptr, &lossy) && !lossy;
	});
	std::wstring folder = choice.folder, toldOffline;
	std::optional<window::Question> ask;
	if (folder.empty() || chooseGame)
		ask = window::Question{{gc::GameCheck::NoFolder, {}}, folder.empty() ? sfxt::gamechoice::Suggestion(launch.self, [](const std::wstring& at) { return Exists(at + L"\\" + kGameExe); }) : folder, folder.empty()};
	window::Window pages;
	for (;;) {
		if (ask) {
			const window::Answer answer = pages.AskGame(*ask, check);
			if (answer.kind == window::Answer::Kind::Unavailable) { // no window: the page's words in a plain box
				const std::wstring words = sfxt::patch::Widen(gc::Of(ask->finding.check).title + std::string("\n\n") + gc::Line(ask->finding));
				Log(L"no window for the page: %s", words.c_str());
				MessageBoxW(nullptr, words.c_str(), L"SFxT Ember", MB_ICONWARNING | MB_OK);
				return 1;
			}
			if (answer.kind == window::Answer::Kind::Close) {
				Log(L"closed without a start");
				return 0;
			}
			folder = answer.folder;
			// The folder page shows the folder's check, the offline page says it: an offline copy was told so on either, and
			// stays told for this start of the launcher while the folder is the same (a problem page after it, Try again).
			if (answer.chosen || ask->finding.check == gc::GameCheck::OkOffline) toldOffline = folder;
			else if (toldOffline != folder) toldOffline.clear();
			if (answer.chosen) {
				kept.gameDirectory = sfxt::patch::Narrow(folder);
				SaveSettings(kept);
			}
			ask.reset();
		}
		if ((ask = Preflight(folder, check, toldOffline, launch, documents))) continue;
		if (!SettleSave(pages, documents, kept)) {
			Log(L"closed at the save question");
			return 0;
		}
		pages.Close(); // the window goes before the game comes
		const Outcome outcome = PlayWithReports(folder, launch, courier);
		if (outcome.finding.check == gc::GameCheck::Ok) return static_cast<int>(outcome.exitCode);
		ask = window::Question{outcome.finding, folder};
	}
}