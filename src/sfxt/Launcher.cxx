// SFxT netplay launcher: starts SFTK.exe with SfxtSidecar.dll injected from this folder, so nothing
// is put in the game's folder. The game is the copy the player chose (GameChoice.hxx): the path given
// (an SFTK.exe or its folder, as `--game <folder>` or a bare argument), else the folder remembered from
// an earlier start (game-folder.txt), else the one they pick in a folder box; never a Steam library's or
// a registry key's. SfxtSidecar.dll and GGPO.dll sit beside this launcher. Nothing here waits for
// Steam: the Community Fix SFTK.exe imports no steam_api.dll and runs without Steam (several instances
// at once on the test PC, each from its own copy: --game); only Steam's own SFTK.exe needs Steam
// running and owning the game, the same as launching it normally.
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
// SfxtLauncher.exe [--game <folder>|<SFTK.exe>] [--patch-reference <folder>] [--no-patch] [--fast-boot on|off]
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <share.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <detours/detours.h>

#include "DataDir.hxx"
#include "OneGame.hxx"
#include "XliveRedirect.hxx"
#include "FastBoot.hxx"
#include "Documents.hxx"
#include "FirstStart.hxx"
#include "GameChoice.hxx"
#include "LeftOvers.hxx"
#include "patch/Patch.hxx"
#include "DropInCore.hxx"

namespace {

constexpr const wchar_t* kAppId = L"209120";
constexpr const wchar_t* kGameExe = sfxt::gamechoice::kGameExe;

FILE* g_log;
std::wstring g_dataDir;

void Log(const wchar_t* format, ...) {
	if (!g_log) return;
	va_list args;
	va_start(args, format);
	vfwprintf(g_log, format, args);
	va_end(args);
	fputwc(L'\n', g_log);
	fflush(g_log);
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

// The player picks the game's folder (GameChoice.hxx: asked when none was named or remembered): a folder box, again
// until the folder holds SFTK.exe; empty when they cancel.
std::wstring PickGameFolder() {
	std::wstring picked;
	if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return picked;
	for (bool again = true; again;) {
		again = false;
		IFileOpenDialog* box = nullptr;
		if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&box)))) break;
		DWORD options = 0;
		box->GetOptions(&options);
		box->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
		box->SetTitle(L"SFxT Ember: choose the Street Fighter X Tekken folder to play (the one with SFTK.exe)");
		IShellItem* item = nullptr;
		PWSTR path = nullptr;
		if (SUCCEEDED(box->Show(nullptr)) && SUCCEEDED(box->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
			picked = path;
			CoTaskMemFree(path);
			if (!Exists(picked + L"\\" + kGameExe)) {
				MessageBoxW(nullptr, (L"There is no SFTK.exe in " + picked + L". Choose the game's own folder.").c_str(), L"SFxT Ember",
				            MB_ICONWARNING | MB_OK);
				picked.clear();
				again = true;
			}
		}
		if (item) item->Release();
		box->Release();
	}
	CoUninitialize();
	return picked;
}

// The box about an outdated release, once per game folder and manifest version (patch\outdated-warned.txt): every
// start still logs it, and the room refuses the game online.
void WarnOutdatedOnce(const std::wstring& game, const std::wstring& package, const sfxt::patch::Manifest& m, const std::string& release) {
	namespace patch = sfxt::patch;
	const std::wstring file = package + L"\\outdated-warned.txt";
	const std::string stamp = m.version + " " + patch::Narrow(game) + "\n";
	std::vector<uint8_t> saved;
	if (patch::ReadFile(file, saved) && std::string(saved.begin(), saved.end()) == stamp) return;
	patch::WriteFileAtomic(file, std::vector<uint8_t>(stamp.begin(), stamp.end()));
	const std::wstring text = Widen(patch::OutdatedNote(m, release)) + L".\n\nThis game (" + game + L") has " + Widen(m.Name(release)) +
	                          L" data. Every SFxT Ember player needs " + Widen(m.Name(m.target)) + L": download it from the Community "
	                          L"Fix links, unpack it to a folder of its own and start SFxT Ember with that game. The game starts now "
	                          L"for offline play.";
	MessageBoxW(nullptr, text.c_str(), L"SFxT Ember", MB_ICONWARNING | MB_OK);
}

// The Ember SFxT Patch: check the game data (as the game will read it, overlay applied) and build what is
// missing into the overlay. Logged; a game that still differs starts all the same (the room tells). An earlier
// release of the target (Complete PC Fix v1.1, the manifest's outdated sources) gets no overlay: it plays its own data
// offline, its player is told once per game folder to update the game, and online rooms are closed to it.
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
	if (const std::string release = patch::Release(m, patch::FolderResolver(game)); m.Outdated(release)) {
		const std::string note = patch::OutdatedNote(m, release);
		Log(L"patch: %hs", note.c_str());
		patch::WriteOverlayIndex(overlay, m, {}); // nothing served: the game reads its own files
		WarnOutdatedOnce(game, package, m, release);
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
// dir, and so the launcher's own SteamAppId, SteamGameId and SFXT_PATCH_OVERLAY take precedence over it; PATH is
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

// Which xlive.dll the game gets: Ember's beside this launcher, or empty for the game folder's own. Ember's answers all
// 114 ordinals itself and loads no other DLL (BUILD_PLAN D23, COMPAT), so the game folder needs nothing of ours and its
// own xlive.dll (XLiveLessNess on the Community Fix) is never loaded. SFXT_XLIVE=game is the way back to it.
std::wstring ChooseXlive(const std::wstring& self) {
	if (!_wcsicmp(Environment(L"SFXT_XLIVE").c_str(), L"game")) {
		Log(L"xlive: the game's own (SFXT_XLIVE=game)");
		return {};
	}
	const std::wstring ember = self + L"xlive.dll";
	if (!Exists(ember)) {
		Log(L"xlive: no xlive.dll beside the launcher; the game's own");
		return {};
	}
	Log(L"xlive: Ember's, complete (all 114 ordinals; no compat stub, no XLiveLessNess)");
	return ember;
}

// The player's save from before Ember's xlive (FirstStart.hxx CarryOverSource, SAVES.md §1b), copied once into the
// folder the game now reads, so a Beta 1 or Community Fix player keeps their progress. In the Documents the game will
// use (the instance's with SFXT_DOCUMENTS=instance, Documents.hxx, so an e2e seed can carry an XLiveLessNess folder),
// only with the save patch's offline folder (not SFXT_SAVE_XUID=online), and only for Ember's xlive (XLiveLessNess
// keeps reading its own folder).
void CarryOverSave() {
	if (!_wcsicmp(Environment(L"SFXT_SAVE_XUID").c_str(), L"online")) return;
	std::wstring documents;
	if (!_wcsicmp(Environment(L"SFXT_DOCUMENTS").c_str(), L"instance")) {
		documents = sfxt::documents::Root(g_dataDir);
	} else {
		wchar_t personal[MAX_PATH]{};
		if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, personal))) documents = personal;
	}
	if (documents.empty()) return;
	const std::filesystem::path from = sfxt::firststart::CarryOverSource(documents);
	if (from.empty()) return;
	std::error_code ec;
	if (sfxt::firststart::CarryOverSave(documents, from, ec))
		Log(L"save: the save in savedata\\%s copied to savedata\\%s (the game's folder with Ember's xlive; the original is kept)",
			from.filename().c_str(), sfxt::firststart::kOfflineFolder);
	else
		Log(L"save: could not copy savedata\\%s to savedata\\%s (%hs)", from.filename().c_str(), sfxt::firststart::kOfflineFolder,
			ec.message().c_str());
}

// A file's version resource ProductName, empty when it has none.
std::wstring ProductName(const std::wstring& path) {
	DWORD handle = 0;
	const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &handle);
	std::vector<BYTE> info(size);
	if (!size || !GetFileVersionInfoW(path.c_str(), 0, size, info.data())) return {};
	const WORD* translation = nullptr;
	UINT length = 0;
	if (!VerQueryValueW(info.data(), L"\\VarFileInfo\\Translation", (void**)&translation, &length) || length < 4) return {};
	wchar_t key[64];
	swprintf_s(key, L"\\StringFileInfo\\%04x%04x\\ProductName", translation[0], translation[1]);
	const wchar_t* value = nullptr;
	if (!VerQueryValueW(info.data(), key, (void**)&value, &length) || !length) return {};
	return value;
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
		lo::File f{it->path().filename().wstring(), ProductName(it->path().wstring())};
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

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
	char dll[MAX_PATH];
	GetModuleFileNameA(nullptr, dll, MAX_PATH);
	strrchr(dll, '\\')[1] = '\0';
	wchar_t self[MAX_PATH];
	GetModuleFileNameW(nullptr, self, MAX_PATH);
	*(wcsrchr(self, L'\\') + 1) = L'\0';
	ReadEnvFile(self); // first: it may name the data dir
	OpenLog();

	std::wstring exe;
	int argc = 0;
	wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	std::wstring reference;
	bool usePatch = true;
	const char* fastBoot = nullptr; // --fast-boot: "1" or "0" for sfxt.env
	for (int i = 1; i < argc; i++) {
		if (!wcscmp(argv[i], L"--patch-reference")) reference = i + 1 < argc ? argv[++i] : L"";
		else if (!wcscmp(argv[i], L"--fast-boot")) {
			const wchar_t* value = i + 1 < argc ? argv[++i] : L"";
			if (!wcscmp(value, L"on")) fastBoot = "1";
			else if (!wcscmp(value, L"off")) fastBoot = "0";
			else Log(L"--fast-boot %s: expected on or off, setting left as it is", value);
		}
		else if (!wcscmp(argv[i], L"--no-patch")) usePatch = false;
		else exe = wcscmp(argv[i], L"--game") ? argv[i] : i + 1 < argc ? argv[++i] : L"";
	}
	// The game: the copy the player named or chose before, never one a Steam or registry lookup found (GameChoice.hxx).
	const auto hasGame = [](const std::wstring& folder) { return Exists(folder + L"\\" + kGameExe); };
	const std::wstring remembered = std::wstring(self) + sfxt::gamechoice::kRememberedFile;
	sfxt::gamechoice::Choice choice = sfxt::gamechoice::Choose(exe, Widen(ReadText(remembered)), hasGame);
	if (choice.folder.empty() && !exe.empty()) {
		Fail(L"There is no SFTK.exe in " + sfxt::gamechoice::FolderOf(exe) + L". Start this with --game \"<the game's folder>\".");
		return 2;
	}
	if (choice.folder.empty()) choice = {PickGameFolder(), true};
	if (choice.folder.empty()) {
		Fail(L"No game folder was chosen. Start SFxT Ember again and choose the Street Fighter X Tekken folder (the one with SFTK.exe).");
		return 2;
	}
	if (choice.remember) {
		const std::string text = sfxt::patch::Narrow(choice.folder) + "\n";
		if (sfxt::patch::WriteFileAtomic(remembered, std::vector<uint8_t>(text.begin(), text.end())))
			Log(L"game folder %s remembered", choice.folder.c_str());
		else
			Log(L"game folder: could not write %s", remembered.c_str());
	}
	exe = choice.folder + L"\\" + kGameExe;
	std::wstring dir = choice.folder;
	// One game per player (OneGame.hxx): before anything of the game folder is touched.
	if (!xlive::SeveralGamesMeant(Environment(L"SFXT_INSTANCE").c_str()) && !xlive::ClaimOneGame()) {
		const std::wstring name = std::filesystem::path(exe).filename().wstring();
		const DWORD other = xlive::OtherProcessNamed(name.c_str(), GetCurrentProcessId());
		Log(L"already running: %s (process %lu, 0: still being started); not started again", exe.c_str(), other);
		MessageBoxW(nullptr, xlive::AlreadyRunningText(name, other).c_str(), L"SFxT Ember", MB_ICONWARNING | MB_OK);
		return 1;
	}
	const bool inside = sfxt::patch::Inside(dir, self);
	if (inside) {
		const std::wstring text = L"SFxT Ember is inside the game folder (" + std::wstring(self) + L"). Move the SFxT Ember folder out of "
		                          L"the game folder, to a folder of its own, and start it from there: inside it, the Ember SFxT Patch "
		                          L"cannot line up the game data (data unknown, DLC locked). The game starts now as it is.";
		Log(L"left-overs: %s", text.c_str());
		MessageBoxW(nullptr, text.c_str(), L"SFxT Ember", MB_ICONWARNING | MB_OK);
	}
	if (!inside && !sfxt::patch::Inside(self, dir)) MoveLeftOvers(dir); // "starts as it is": nothing moves then
	char built[MAX_PATH];
	strcpy_s(built, dll);
	strcat_s(built, "SfxtSidecar.dll");
	if (GetFileAttributesA(built) == INVALID_FILE_ATTRIBUTES) {
		Fail(L"SfxtSidecar.dll is missing beside the launcher (" + std::wstring(self) + L"). Reinstall SFxT Ember.");
		return 1;
	}
	// Inject a copy so a running game never locks the DLL the build writes.
	strcat_s(dll, "SfxtSidecar.run.dll");
	CopyFileA(built, dll, FALSE);
	LPCSTR dlls[] = {dll};
	Log(L"game %s", exe.c_str());
	// The game resolves the sidecar's own imports (fmt, spdlog, zlib1) from its folder
	// and PATH, not from the sidecar's: put this folder first on the PATH it inherits.
	std::string path = std::string(dll, strrchr(dll, '\\') - dll) + ";";
	if (const char* old = getenv("PATH")) path += old;
	SetEnvironmentVariableA("PATH", path.c_str());
	if (usePatch) LinePatch(dir, self, reference);
	// Started by us, not by Steam: SteamAPI_Init finds the app this way.
	SetEnvironmentVariableW(L"SteamAppId", kAppId);
	SetEnvironmentVariableW(L"SteamGameId", kAppId);
	// I11: the game's sidecar is this launcher's, so an xlive.dll in a drop-in folder (ember.ini beside it) loads none.
	SetEnvironmentVariableW(L"SFXT_LAUNCHED", L"1");
	// I11: the DLC packs in Ember's own dlc folder win over the install's XLiveLessNess\dlc (Content.cxx), unless set.
	if (Environment(L"SFXT_DLC_DIR").empty()) SetEnvironmentVariableW(L"SFXT_DLC_DIR", (std::wstring(self) + L"dlc").c_str());
	if (fastBoot) {
		SetEnvironmentVariableA("SFXT_FAST_BOOT", fastBoot); // sfxt.env was read before the arguments
		const std::wstring path = std::wstring(self) + L"sfxt.env"; // the same file, by its wide name
		const std::string text = sfxt::fastboot::SetEnvValue(ReadText(path), "SFXT_FAST_BOOT", fastBoot);
		if (sfxt::patch::WriteFileAtomic(path, std::vector<uint8_t>(text.begin(), text.end()))) Log(L"fast boot %hs saved in sfxt.env", *fastBoot == '1' ? "on" : "off");
		else Log(L"fast boot: could not write %s", path.c_str());
	}

	const std::wstring xlive = ChooseXlive(self);
	if (!xlive.empty()) CarryOverSave();
	std::wstring cmd = L"\"" + exe + L"\"";
	STARTUPINFOW si{sizeof(si)};
	PROCESS_INFORMATION pi{};
	const DWORD flags = CREATE_DEFAULT_ERROR_MODE | (xlive.empty() ? 0 : CREATE_SUSPENDED);
	if (!DetourCreateProcessWithDllsW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, flags, nullptr, dir.c_str(), &si, &pi, 1,
	                                   dlls, nullptr)) {
		Fail(L"Could not start the game (error " + std::to_wstring(GetLastError()) + L").");
		return 1;
	}
	if (!xlive.empty()) {
		std::wstring why;
		if (!sfxt::launcher::RedirectImport(pi.hProcess, "xlive.dll", xlive, why)) {
			TerminateProcess(pi.hProcess, 1);
			CloseHandle(pi.hThread);
			CloseHandle(pi.hProcess);
			Fail(L"Could not give the game Ember's xlive.dll: " + why + L". SFXT_XLIVE=game in sfxt.env starts it with its own.");
			return 1;
		}
		Log(L"xlive: Ember's %s", xlive.c_str());
		ResumeThread(pi.hThread);
	}
	Log(L"started %lu", pi.dwProcessId);
	CloseHandle(pi.hThread);
	// The launcher stays until the game ends, so a Steam shortcut to it shows the game as running.
	WaitForSingleObject(pi.hProcess, INFINITE);
	DWORD code = 0;
	GetExitCodeProcess(pi.hProcess, &code);
	Log(L"game ended (%lu)", code);
	CloseHandle(pi.hProcess);
	return static_cast<int>(code);
}
