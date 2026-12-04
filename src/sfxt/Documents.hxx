#pragma once

#include <string>

namespace sfxt::game {
class HookSet;
}

// Ember's own Documents folder (Kate, 2026-12-04; notes/sfxt/SAVES_AND_VERSIONS.md B.1): the game roots its saves
// (CAPCOM\SFTK\savedata\<xuid>\) and its config.ini and input.ini at SHGetFolderPath(CSIDL_PERSONAL), and the sidecar
// answers that one folder with <data dir>\documents for every player. Ember's game then never reads or writes the
// player's Documents\CAPCOM\SFTK, so a Steam install or the game played without Ember cannot touch Ember's save and
// settings, nor Ember theirs. A save made before is copied in only when the player says so (FirstStart.hxx). Each e2e
// instance has its own data dir, so its own save. The rules are inline (the unit test includes this header alone);
// Documents.cxx hooks the calls.
namespace sfxt::documents {

// CSIDL_PERSONAL (5, "My Documents") with any CSIDL_FLAG_* bits (the high byte, CSIDL_FLAG_MASK 0xFF00), nothing else.
constexpr int kCsidlPersonal = 0x05, kCsidlFlagMask = 0xFF00;
inline bool IsPersonal(int csidl) { return (csidl & ~kCsidlFlagMask) == kCsidlPersonal; }

// Ember's Documents folder: <data dir>\documents; empty when the data dir is not known.
inline std::wstring Root(const std::wstring& dataDir) { return dataDir.empty() ? std::wstring() : dataDir + L"\\documents"; }

// The folder the game is given, or empty when it cannot be (the player's Documents then stay, and the launcher asks no
// save question): the game takes the path in the ANSI code page into a MAX_PATH buffer and appends
// CAPCOM\SFTK\savedata\<xuid>\save.dat (about 50 more characters), so it must be short and spelled exactly there
// (`spelledInAnsi`). The sidecar and the launcher both decide by this.
constexpr std::size_t kMaxRoot = 260 - 64;
template <class SpelledInAnsi> std::wstring UsableRoot(const std::wstring& dataDir, SpelledInAnsi spelledInAnsi) {
	const std::wstring root = Root(dataDir);
	return !root.empty() && root.size() <= kMaxRoot && spelledInAnsi(root) ? root : std::wstring();
}

// DllMain, into the port base's hooks: creates the folder and hooks SHGetFolderPathA/W for CSIDL_PERSONAL. Logs
// `sidecar: documents <path>`, or `sidecar: documents player (<why>)` when the folder cannot be used.
void Attach(game::HookSet& hooks);

} // namespace sfxt::documents
