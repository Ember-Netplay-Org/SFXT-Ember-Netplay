// Ember's files left in the game folder (B163). A player who once unpacked Ember into the game folder, or kept an old
// drop-in there, has two Embers: starting the old one runs an old protocol that cannot join the current rooms, and the
// game resolves the sidecar's DLLs (GGPO, fmt, spdlog, zlib1, sentry) from its own folder before the launcher's. The
// launcher moves those files into a backup folder in the game folder (Launcher.cxx MoveLeftOvers) when it runs from
// another folder. These rules say which files are Ember's: only those move. The one other file touched is the install's
// own xlive.dll that Install-DropIn.ps1 kept under another name, renamed back once Ember's has moved (XliveToRestore).
// Header-only, no Windows includes (the unit test includes it alone).
#pragma once

#include <cwctype>

#include "../xlive/include/EmberSidecar.hxx"
#include <string>
#include <vector>

namespace sfxt::leftovers {

// A file at the game folder's root: its name, its version resource's ProductName (empty when it has none), and whether
// its bytes name the EmberNet_Version export (an Ember xlive.dll from before it had a version resource).
struct File {
	std::wstring name;
	std::wstring product;
	bool emberNetExport = false;
};

constexpr const wchar_t* kProduct = xlive::sidecar::kProduct; // the ProductName of Ember's xlive.dll and SfxtSidecar.dll
constexpr const wchar_t* kXlive = L"xlive.dll";
constexpr const wchar_t* kIni = L"ember.ini";
constexpr const wchar_t* kSidecar = xlive::sidecar::kFile;
constexpr const wchar_t* kSidecarCopy = xlive::sidecar::kRunCopy; // the launcher's injected copy

// Names no one but Ember uses (every release's launcher, sidecar and its injected copy, bridge and patch tool, sfxt.env).
// Not sfxt_xlive_compat.dll: that offline stub is a third party's, and an install's own xlive.dll may need it.
constexpr const wchar_t* kEmberNames[] = {L"SfxtLauncher.exe", L"sfxt-ember-launcher.exe", L"SfxtSidecar.dll", L"SfxtSidecar.run.dll",
                                          L"sfxt-bridge.exe", L"SfxtPatch.exe", L"sfxt.env"};
// What Ember's release ships beside the sidecar under names other software uses too: Ember's only with its sidecar.
constexpr const wchar_t* kShippedNames[] = {L"GGPO.dll", L"fmt.dll", L"spdlog.dll", L"zlib1.dll", L"sentry.dll",
                                            L"crashpad_handler.exe", L"crashpad_wer.dll"};

inline bool SameName(const std::wstring& a, const wchar_t* b) {
	size_t i = 0;
	for (; i < a.size() && b[i]; ++i)
		if (std::towlower(a[i]) != std::towlower(b[i])) return false;
	return i == a.size() && !b[i];
}

template <size_t N>
bool OneOf(const std::wstring& name, const wchar_t* const (&names)[N]) {
	for (const wchar_t* n : names)
		if (SameName(name, n)) return true;
	return false;
}

// Ember's own file by itself: an xlive.dll only by its version resource or its EmberNet export (never by its name: the
// game's XLiveLessNess has one too), anything else by Ember's version resource or by a name only Ember uses.
inline bool IsEmber(const File& f) {
	if (SameName(f.name, kXlive)) return f.product == kProduct || f.emberNetExport;
	return f.product == kProduct || OneOf(f.name, kEmberNames);
}

// A name other software uses too: Ember's only beside Ember's sidecar.
inline bool IsShared(const std::wstring& name) { return OneOf(name, kShippedNames); }

// Ember's sidecar, which makes the shared names beside it Ember's: SfxtSidecar.dll, or its injected copy with Ember's
// version resource.
inline bool IsSidecar(const File& f) {
	return (SameName(f.name, kSidecar) && IsEmber(f)) || (SameName(f.name, kSidecarCopy) && f.product == kProduct);
}

// What to move away, in order: `files` first, then `sidecars`, and those only when every shared name of `files` moved
// (a sidecar left behind keeps the DLLs left beside it Ember's for the next start).
struct Moves {
	std::vector<std::wstring> files;
	std::vector<std::wstring> sidecars;
};

// The files of `files` (the game folder's root) to move away. `dropIn`: ember.ini there names an Ember folder outside the
// game folder (the portable drop-in start, PORTABLE.md), whose xlive.dll and ember.ini stay where they are.
inline Moves ToMove(const std::vector<File>& files, bool dropIn) {
	bool sidecar = false;
	for (const File& f : files) sidecar |= IsSidecar(f);
	Moves out;
	for (const File& f : files) {
		bool move;
		// ember.ini goes with the rest (even beside XLiveLessNess's xlive.dll): read by no one but an Ember xlive.dll,
		// it would make the next drop-in installed there point at the old folder.
		if (SameName(f.name, kIni)) move = !dropIn;
		else if (SameName(f.name, kXlive)) move = !dropIn && IsEmber(f);
		else move = IsEmber(f) || (sidecar && IsShared(f.name));
		if (!move) continue;
		(SameName(f.name, kSidecar) || SameName(f.name, kSidecarCopy) ? out.sidecars : out.files).push_back(f.name);
	}
	return out;
}

// The names Install-DropIn.ps1 keeps the install's own xlive.dll under, in the order its -Uninstall puts one back.
constexpr const wchar_t* kKeptXlives[] = {L"xlive.xlln.dll", L"xlive.pre-ember.dll"};

// The kept xlive.dll to rename back to xlive.dll after the moves, so SFTK.exe still starts by itself: the first of
// kKeptXlives in `root` (the names left at the game folder's root), and only when Ember's xlive.dll moved and no xlive.dll
// is left. Empty otherwise.
inline std::wstring XliveToRestore(const std::vector<std::wstring>& root, bool emberXliveMoved) {
	if (!emberXliveMoved) return {};
	for (const std::wstring& name : root)
		if (SameName(name, kXlive)) return {};
	for (const wchar_t* kept : kKeptXlives)
		for (const std::wstring& name : root)
			if (SameName(name, kept)) return name;
	return {};
}

} // namespace sfxt::leftovers
