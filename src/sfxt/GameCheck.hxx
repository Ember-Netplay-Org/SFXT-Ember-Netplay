// What the launcher found about the game it is to start: one typed result, from the folder check before a start and from
// the start itself, and the plain words each result shows on the launcher's pages (src/ember/SfxtLauncherWindow). The
// checks and their words are notes/sfxt/SAVES_AND_VERSIONS.md section 4C, with Kate's 2026-12-04 answers: only the
// Community Complete PC Fix is supported (a Steam copy is told so), v1.1 plays offline (the one place the words name
// v1.2), and nothing ever tells a player to download game files. Every fact about a result is in its row of kResults.
// Header-only, no Windows includes (the unit test includes it alone).
#pragma once

#include <cstdio>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>

namespace sfxt::gamecheck {

enum class GameCheck {
	Ok,                 // the Complete PC Fix v1.2: plays online
	OkOffline,          // the Complete PC Fix v1.1: plays offline (4C row 4, Kate)
	NoFolder,           // none chosen yet: the first start
	FolderGone,         // the folder is not there (moved, renamed, a drive not connected) (row 1)
	NoGame,             // the folder holds no SFTK.exe (row 1)
	NotTheGame,         // SFTK.exe without the game's data folders (rows 2 and 4)
	UnsupportedVersion, // the 2012 retail SFTK.exe (row 3)
	SteamCopy,          // the Steam copy: not supported (Kate, 2026-12-04)
	CannotWrite,        // Ember's data or save folder cannot be written, or the disk is full (row 6)
	WontStart,          // Windows did not start the game, or Ember could not give it its parts (row 8)
	ExitedEarly,        // the game ended before the sidecar said it was in (row 12)
	ExeChanged,         // the sidecar did not know the running SFTK.exe (row 9)
};

// How a result reads: good news, a note, a question, a problem (the page's tone).
enum class Mood { Good, Note, Question, Problem };

// One result's facts: its name (the log, --render-page), its mood, whether the game may start from the folder, and its
// words: the page's title, its one line (`{}` stands for the finding's detail), and the label of the row that starts the
// game from the same folder (empty: none is offered, as only another folder can help).
struct Result {
	GameCheck check;
	const char* name;
	Mood mood;
	bool playable;
	const char *title, *line, *startLabel;
};

constexpr const char* kAgain = " Choose the game folder again, or start the game without SFxT Ember to check that it runs.";

constexpr Result kResults[] = {
	{GameCheck::Ok, "ok", Mood::Good, true, "Ready to play", "Street Fighter X Tekken, Complete PC Fix. Ready to play online.", "Start the game"},
	{GameCheck::OkOffline, "offline", Mood::Note, true, "This copy plays offline",
	 "Complete PC Fix v1.1: it plays offline. Online play needs the Complete PC Fix v1.2.", "Start offline"},
	{GameCheck::NoFolder, "no-folder", Mood::Question, false, "Where is Street Fighter X Tekken?",
	 "Choose the folder that holds SFTK.exe, the game you play.", ""},
	{GameCheck::FolderGone, "folder-gone", Mood::Problem, false, "The game folder is not there",
	 "This folder is not there now. Was it moved or renamed, or is its drive not connected?", "Try again"},
	{GameCheck::NoGame, "no-game", Mood::Problem, false, "No game in this folder",
	 "There is no SFTK.exe in this folder. Choose the folder that holds SFTK.exe.", ""},
	{GameCheck::NotTheGame, "not-the-game", Mood::Problem, false, "Not the whole game",
	 "This folder has SFTK.exe but not the game's patch, resource and stream folders.", ""},
	{GameCheck::UnsupportedVersion, "retail-2012", Mood::Problem, false, "This release cannot be played",
	 "This is the 2012 release of Street Fighter X Tekken, which SFxT Ember cannot run. Choose a newer copy.", ""},
	{GameCheck::SteamCopy, "steam-copy", Mood::Problem, false, "This is the Steam copy",
	 "SFxT Ember plays the Community Complete PC Fix copy, not the Steam copy. Choose that folder.", ""},
	{GameCheck::CannotWrite, "cannot-write", Mood::Problem, false, "SFxT Ember cannot save",
	 "SFxT Ember cannot write to {}. Move SFxT Ember to a folder you own (not Program Files), with some free space.", "Try again"},
	{GameCheck::WontStart, "wont-start", Mood::Problem, false, "The game did not start", "The game did not start ({}).", "Try again"},
	{GameCheck::ExitedEarly, "exited-early", Mood::Problem, false, "The game closed as it started",
	 "The game closed as it started (exit code {}).", "Try again"},
	{GameCheck::ExeChanged, "exe-changed", Mood::Problem, false, "This SFTK.exe cannot be run",
	 "This game's SFTK.exe was changed by another tool, and SFxT Ember cannot run it. Choose another copy.", ""},
};

constexpr const Result& Of(GameCheck c) { return kResults[static_cast<int>(c)]; }
static_assert([] {
	for (int i = 0; i < static_cast<int>(std::size(kResults)); ++i)
		if (static_cast<int>(kResults[i].check) != i) return false;
	return true;
}(), "kResults is in GameCheck's order");

inline const char* Name(GameCheck c) { return Of(c).name; }
inline bool Playable(GameCheck c) { return Of(c).playable; }
inline std::optional<GameCheck> Parse(std::string_view name) {
	for (const Result& r : kResults)
		if (name == r.name) return r.check;
	return std::nullopt;
}

// A result and what it is about: a folder, a reason ("Windows error 5"), or an exit code, as the words name it.
struct Finding {
	GameCheck check = GameCheck::NoFolder;
	std::string detail; // UTF-8; empty when the words need none
};

// "0xC0000135": an exit code as the words show it.
inline std::string ExitCodeText(unsigned long code) {
	char text[16];
	std::snprintf(text, sizeof text, "0x%08lX", code);
	return text;
}

// A finding's line: its row's, the detail in place of `{}`, and, for a start that failed, what the player can do.
inline std::string Line(const Finding& f) {
	std::string line = Of(f.check).line;
	if (const auto at = line.find("{}"); at != std::string::npos) line.replace(at, 2, f.detail);
	const bool startFailed = f.check == GameCheck::WontStart || f.check == GameCheck::ExitedEarly;
	return startFailed ? line + kAgain : line;
}

// Which SFTK.exe a folder holds, by its hash in the patch manifest (patch\manifest.json "executables").
enum class ExeBuild { Unlisted, Community, Steam, Retail2012 };
// Which data it holds, by the files that tell releases apart (patch::Release).
enum class DataRelease { Target, Outdated, Other };

// A manifest's executable as a build: `listed` (its hash is in the manifest), `supported` and `build` its fields (the
// Steam builds' names start "Steam").
inline ExeBuild BuildOf(bool listed, bool supported, std::string_view build) {
	if (!listed) return ExeBuild::Unlisted;
	if (!supported) return ExeBuild::Retail2012;
	return build.substr(0, 5) == "Steam" ? ExeBuild::Steam : ExeBuild::Community;
}

// What the launcher reads from a folder, before any start.
struct FolderFacts {
	bool exists = false, exe = false;
	bool data = false; // its patch, resource and stream folders
	ExeBuild build = ExeBuild::Unlisted;
	DataRelease release = DataRelease::Other;
};

// The game's own data folders, beside SFTK.exe (every file of the manifest is under one of them).
constexpr const wchar_t* kDataFolders[] = {L"patch", L"resource", L"stream"};

// The folder's result, the first that fails in the order the player can fix them. An SFTK.exe the manifest does not list
// passes here: the sidecar knows the builds by their code and reports one it does not know (ExeChanged).
inline GameCheck Judge(const FolderFacts& f) {
	if (!f.exists) return GameCheck::FolderGone;
	if (!f.exe) return GameCheck::NoGame;
	if (!f.data) return GameCheck::NotTheGame;
	if (f.build == ExeBuild::Retail2012) return GameCheck::UnsupportedVersion;
	if (f.build == ExeBuild::Steam) return GameCheck::SteamCopy;
	return f.release == DataRelease::Outdated ? GameCheck::OkOffline : GameCheck::Ok;
}

} // namespace sfxt::gamecheck
