#pragma once

#include <cstring>
#include <string>

namespace sfxt::game {
class HookSet;
}

// The game's Documents folder per instance (SAVES.md §3 recipe A; UNLOCK): the game roots its saves
// (CAPCOM\SFTK\savedata\<xuid>\) and its config.ini and input.ini at SHGetFolderPath(CSIDL_PERSONAL). With
// SFXT_DOCUMENTS=instance the sidecar answers that one folder with <SFXT_DATA_DIR>\documents instead, so an e2e
// instance starts from the seed save the harness put there, never from the player's own Documents, and two instances
// never share a save. Unset (or anything else): the player's Documents, as always. The rules are inline (the unit test
// includes this header alone); Documents.cxx hooks the calls.
namespace sfxt::documents {

// SFXT_DOCUMENTS: "instance" redirects; anything else (unset included) leaves the player's Documents.
inline bool Redirects(const char* env) { return env && !std::strcmp(env, "instance"); }

// CSIDL_PERSONAL (5, "My Documents") with any CSIDL_FLAG_* bits (the high byte, CSIDL_FLAG_MASK 0xFF00), nothing else.
constexpr int kCsidlPersonal = 0x05, kCsidlFlagMask = 0xFF00;
inline bool IsPersonal(int csidl) { return (csidl & ~kCsidlFlagMask) == kCsidlPersonal; }

// The instance's Documents folder: <data dir>\documents; empty when the data dir is not known.
inline std::wstring Root(const std::wstring& dataDir) { return dataDir.empty() ? std::wstring() : dataDir + L"\\documents"; }

// DllMain, into the port base's hooks: with SFXT_DOCUMENTS=instance, creates the folder and hooks SHGetFolderPathA/W
// for CSIDL_PERSONAL. Logs `sidecar: documents <path>|player`.
void Attach(game::HookSet& hooks);

} // namespace sfxt::documents
