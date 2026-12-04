// Which copy of the game the launcher starts (Kate, 2026-12-04: the game data is read from the copy the player chose).
// One owner: the folder the player chose on the launcher's folder page, remembered in Ember's settings (the launcher
// section's gameDirectory, the library's key, SF4 and SFV Ember's too), or the one --game names for one start (rigs and
// power users; remembered only with --remember-game). Nothing else decides it: no Steam library, no registry key, so a
// player with a Steam install and the Community copy always gets the copy they chose. The one suggestion the folder page
// may start on is the launcher's own folder, when SFTK.exe is beside it. Whether the folder can start the game is the
// launcher's check (GameCheck.hxx), not this choice's: a folder that lost its game is shown to the player as it is.
// In the game, the sidecar and xlive take the game folder from the running SFTK.exe itself (game/ModulePlace FolderOf).
// Header-only, no Windows includes (the unit test includes it alone).
#pragma once

#include <cwchar>
#include <cwctype>
#include <functional>
#include <string>

namespace sfxt::gamechoice {

constexpr const wchar_t* kGameExe = L"SFTK.exe";

// A folder as named (the game's folder or its SFTK.exe, as --game takes it), without a trailing separator or line end;
// empty stays empty.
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
	std::wstring folder; // empty: none yet, the folder page asks
	bool remember = false; // a new choice, for Ember's settings
};

// The game folder for this start: the one --game named (`asked`; remembered only when `keepAsked` and it differs from
// the remembered one), else the remembered one, else none.
inline Choice Choose(const std::wstring& asked, bool keepAsked, const std::wstring& remembered) {
	const std::wstring named = FolderOf(asked), kept = FolderOf(remembered);
	if (!named.empty()) return {named, keepAsked && named != kept};
	return {kept, false};
}

// Where the folder page starts when nothing is chosen: the launcher's own folder (`self`) when it holds SFTK.exe, else
// nothing.
inline std::wstring Suggestion(const std::wstring& self, const std::function<bool(const std::wstring&)>& hasGame) {
	const std::wstring folder = FolderOf(self);
	return hasGame(folder) ? folder : std::wstring();
}

} // namespace sfxt::gamechoice
