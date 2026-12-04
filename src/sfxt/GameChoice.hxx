// Which copy of the game the launcher starts (Kate, 2026-12-04: the game data is read from the copy the player chose).
// One owner: the folder the player named, with --game, or picked in the launcher's folder box, remembered beside the
// launcher (game-folder.txt) for the starts after. Nothing else decides it: no Steam library, no registry key, no guess
// from where Ember sits, so a player with both a Steam install and the Community copy always gets the copy they chose.
// In the game, the sidecar and xlive take the game folder from the running SFTK.exe itself (game/ModulePlace FolderOf).
// Header-only, no Windows includes (the unit test includes it alone).
#pragma once

#include <cwchar>
#include <cwctype>
#include <functional>
#include <string>

namespace sfxt::gamechoice {

constexpr const wchar_t* kGameExe = L"SFTK.exe";
// Beside the launcher: the chosen folder, UTF-8, one line.
constexpr const wchar_t* kRememberedFile = L"game-folder.txt";

// What --game named (the game's folder or its SFTK.exe), as a folder without a trailing separator; empty stays empty.
inline std::wstring FolderOf(std::wstring named) {
	while (!named.empty() && (named.back() == L'\\' || named.back() == L'/' || named.back() == L'\r' || named.back() == L'\n')) named.pop_back();
	const std::size_t exe = std::wcslen(kGameExe);
	if (named.size() > exe) {
		const std::wstring tail = named.substr(named.size() - exe);
		const wchar_t sep = named[named.size() - exe - 1];
		bool same = true;
		for (std::size_t i = 0; i < exe; ++i) same = same && std::towlower(tail[i]) == std::towlower(kGameExe[i]);
		if (same && (sep == L'\\' || sep == L'/')) named.resize(named.size() - exe - 1);
	}
	return named;
}

struct Choice {
	std::wstring folder; // empty: none usable, the player is asked
	bool remember = false; // a new choice, to be written to kRememberedFile
};

// The game folder for this start: the one --game named (`asked`), else the remembered one (`remembered`), each only when
// `hasGame(folder)` (it holds SFTK.exe). A remembered folder that lost its game is no choice: the player is asked again.
inline Choice Choose(const std::wstring& asked, const std::wstring& remembered, const std::function<bool(const std::wstring&)>& hasGame) {
	const std::wstring named = FolderOf(asked), kept = FolderOf(remembered);
	if (!named.empty()) return hasGame(named) ? Choice{named, named != kept} : Choice{};
	if (!kept.empty() && hasGame(kept)) return {kept, false};
	return {};
}

} // namespace sfxt::gamechoice
