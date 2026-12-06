#pragma once

#include <windows.h>

#include <cstdint>
#include <string>

namespace sfxt::game {
class HookSet;
struct PortAddresses;
}

// The sidecar's own declarations: its log and its menu hooks. Addresses are VAs at the preferred base 0x400000 (the
// running exe's tables: game/PortAddresses for the port base, game/BattleAddresses for the rollback core); Rebase()
// moves them to the loaded image.
namespace sfxt {

inline uintptr_t Rebase(uintptr_t va) {
	return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)) + va - 0x400000;
}

// <data dir>\\sfxt.log (SFXT_DATA_DIR, else %APPDATA%\\sfxt: instance::DataDir), one line per call (Log.cxx). The
// line is queued; the log's own thread writes it (HITCH), so a call never waits on the disk.
void Log(const char* fmt, ...);
// Writes what is queued now on the calling thread: before a crash or an exit, whose lines must be on disk. wait false
// gives up when the log's thread is writing just then (a process going down: that thread may be gone).
void FlushLog(bool wait = true);
// Opens the log (Log.cxx): the last run's moves to sfxt.prev.log. DllMain calls it once, before any other thread of
// the sidecar runs; without a data dir the lines go nowhere.
void OpenLog();
// sfxt.log's path, for a reader of its tail (a desync's report); empty without a data dir.
std::wstring LogPath();

// The sidecar's menu-side hooks (Match.cxx): fast boot (SFXT_FAST_BOOT, docs/design/online/FAST_BOOT.md), the menu
// pads' update, the dialog log, at the running build's sites, into the port base's hooks (DllMain commits them).
void AttachMenuHooks(game::HookSet& hooks, const game::PortAddresses& port);
// A lab build's work on the menu pads at each of their updates, after Ember's hold and the boot's press (DevLaunch's
// PadFrame: SFXT_PRESS's presses and the developer's Versus); DllMain, once. A player build sets none.
void SetMenuPadDevelopment(void (*padFrame)(DWORD* entries));
// The game layer's menu hooks (game/MenuFlow, game/VersusLaunch) in a HookSet of their own: once, after the port
// base's hooks have gone in.
void InstallGameMenuHooks();
// The title waits for Start this frame (its titleWait or vf38 state runs): fast boot arms its press. True while that
// press is still to come and the attract countdown is frozen.
bool FastBootAtTitle();
// A room match's local input: points menu pad entry 0 (the entry the online fight's local read is, game/VersusLaunch's
// player record 0 through PadIo::ReadLocal) at the player's device — the keyboard the pad update saw pressed when
// Ember's menu was last moved with one, else `padDevice` (an XInput slot). Fast boot's boot-time pick gave the entry a
// pad, and the game's own "the pressing device is the player's" path never runs for the keyboard because the launch
// skips the title and the select screens. No-op until the pad manager and the assign have run. Game thread.
void TakeLocalFightDevice(bool keyboardWasLast, int padDevice);

} // namespace sfxt
