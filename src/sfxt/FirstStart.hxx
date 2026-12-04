#pragma once

#include <filesystem>
#include <utility>
#include <vector>
#include <system_error>

// Ember's own save (Kate, 2026-12-04; notes/sfxt/SAVES_AND_VERSIONS.md part B): the game's Documents folder is Ember's
// (Documents.hxx: <data dir>\documents), so its save, config.ini and input.ini are apart from every other install of the
// game, Steam's included. A save the player made before is carried over only when they say so: while the question was
// never answered and the player has a save in their Documents, the launcher asks, once (its answer is kept in Ember's
// settings, LauncherSettings.hxx), even when Ember made a save of its own meanwhile (a drop-in start, a start whose window
// could not open). Copy takes the save folder and the two settings files; the player's files are only read.
// The save is <Documents>\CAPCOM\SFTK\savedata\<xuid %016I64x>\save.dat (SAVES.md section 1). The rules are inline (the unit
// test includes this header alone).
namespace sfxt::firststart {

namespace fs = std::filesystem;

// The offline user's save folder (SFXT_SAVE_XUID unset: 0x7F92F9 patched, Instance.hxx SaveXuid::Offline).
constexpr const wchar_t* kOfflineFolder = L"1000100010001000";
// The game's own settings, beside savedata.
constexpr const wchar_t* kSettingsFiles[] = {L"config.ini", L"input.ini"};

inline fs::path GameRoot(const fs::path& documents) { return documents / L"CAPCOM" / L"SFTK"; }
inline fs::path SaveRoot(const fs::path& documents) { return GameRoot(documents) / L"savedata"; }

// A save folder's name: the XUID as 16 lower-case hex digits (%016I64x).
inline bool IsSaveFolderName(const std::wstring& name) {
	if (name.size() != 16) return false;
	for (wchar_t c : name)
		if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f'))) return false;
	return true;
}

// A save the player has: its folder and when its save.dat was last written.
struct ExistingSave {
	fs::path folder; // empty: none
	fs::file_time_type written{};
};

// The newest save in `documents` (any XUID folder: the Community game's, an older Ember's, the Steam game's), empty when
// there is none. The player sees its date before anything is copied.
inline ExistingSave NewestSave(const fs::path& documents) {
	std::error_code ec;
	ExistingSave best;
	for (fs::directory_iterator it(SaveRoot(documents), ec), end; !ec && it != end; it.increment(ec)) {
		std::error_code timeError;
		if (!it->is_directory(timeError) || !IsSaveFolderName(it->path().filename().wstring())) continue;
		const auto written = fs::last_write_time(it->path() / L"save.dat", timeError);
		if (!timeError && (best.folder.empty() || written > best.written)) best = {it->path(), written};
	}
	return best;
}

// What a copy keeps of Ember's own files it would replace: beside them, under this suffix (a name the game never reads).
constexpr const wchar_t* kKeptSuffix = L".before-copy";

// Copy: every file of the save's folder into Ember's offline folder (save.dat last, so the game never finds half a save),
// then config.ini and input.ini (the display settings, and the benchmark rank's hash with them). The player's files are
// only read. Ember's own offline folder and settings files, when it has them, are kept beside under kKeptSuffix first. On a
// failure what the copy made is taken away and Ember's own files put back; false with `failure`.
inline bool CopySave(const ExistingSave& save, const fs::path& playerDocuments, const fs::path& emberDocuments, std::error_code& failure) {
	const fs::path to = SaveRoot(emberDocuments) / kOfflineFolder;
	std::vector<std::pair<fs::path, fs::path>> copies; // from, into
	bool sawSave = false;
	for (fs::directory_iterator it(save.folder, failure), end; !failure && it != end; it.increment(failure)) {
		std::error_code kind;
		if (!it->is_regular_file(kind)) continue;
		if (it->path().filename() == L"save.dat") sawSave = true;
		else copies.emplace_back(it->path(), to / it->path().filename());
	}
	if (failure) return false;
	if (!sawSave) {
		failure = std::make_error_code(std::errc::no_such_file_or_directory);
		return false;
	}
	copies.emplace_back(save.folder / L"save.dat", to / L"save.dat");
	std::vector<fs::path> replaced{to}; // Ember's own, kept beside while the copy runs
	for (const wchar_t* name : kSettingsFiles) {
		std::error_code missing;
		if (!fs::is_regular_file(GameRoot(playerDocuments) / name, missing)) continue;
		copies.emplace_back(GameRoot(playerDocuments) / name, GameRoot(emberDocuments) / name);
		replaced.push_back(GameRoot(emberDocuments) / name);
	}
	const auto kept = [](fs::path path) { return path += kKeptSuffix; };
	std::vector<fs::path> set; // the ones kept beside
	for (const fs::path& own : replaced) {
		std::error_code there;
		if (failure || !fs::exists(own, there)) continue;
		fs::remove_all(kept(own), there);
		fs::rename(own, kept(own), failure);
		if (!failure) set.push_back(own);
	}
	std::vector<fs::path> made;
	if (!failure) fs::create_directories(to, failure);
	for (const auto& [from, into] : copies) {
		if (failure) break;
		fs::copy_file(from, into, fs::copy_options::overwrite_existing, failure);
		if (!failure) made.push_back(into);
	}
	if (!failure) return true;
	std::error_code undo;
	for (const fs::path& file : made) fs::remove(file, undo);
	fs::remove(to, undo); // empty now, unless something else was put there
	for (const fs::path& own : set) fs::rename(kept(own), own, undo);
	return false;
}
} // namespace sfxt::firststart
