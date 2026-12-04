#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>

// The sidecar's own declarations: its build table, its log, its menu hooks. Addresses are VAs at the preferred base
// 0x400000; Rebase() moves them to the loaded image.
namespace sfxt {

inline uintptr_t Rebase(uintptr_t va) {
	return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)) + va - 0x400000;
}

// What the sidecar itself hooks or reads in a build of SFTK.exe 2013-04-05 (Build.cxx). The builds share code and struct
// layouts and were linked separately, so only addresses move (ported with sfxt-re tools/port_addresses.py, each checked
// instruction by instruction). The rollback core's addresses are game/BattleAddresses'; the port base's
// OnlineBuild.hxx's.
struct Build {
	const char* name;
	DWORD linkTime; // PE header TimeDateStamp
	// Battle::Detail::System::Update: only its prologue is read, to tell a packed exe (its code encrypted) from a
	// running one.
	uintptr_t systemUpdate;
	// Pad manager update (stdcall manager): per frame, refreshes the 4 menu pad
	// entries (56 B: +0 device, +4 held, +8 pressed this frame, +12 released, ...).
	uintptr_t padUpdate;
	// Asset integrity check (usercall: eax path, edi extension, esi character; 0 =
	// failed): reads the file in one call and fails when the read comes back short.
	uintptr_t integrityCheck;
	// The CRT's encoded _purecall handler (R6025): set to log the caller before the game quits.
	uintptr_t purecallHandler;
	// Advertise::Title's first waiting state (thiscall title, slot): it counts down to the
	// attract demo (180 frames) unless Start or confirm is pressed.
	uintptr_t titleWait;
};

// <data dir>\\sfxt.log (SFXT_DATA_DIR, else %APPDATA%\\sfxt: instance::DataDir), one line per call (Log.cxx). The
// line is queued; the log's own thread writes it (HITCH), so a call never waits on the disk.
void Log(const char* fmt, ...);
// Writes what is queued now on the calling thread: before a crash or an exit, whose lines must be on disk. jobs: the
// PostLogJob jobs queued among them run here too. wait false gives up
// when the log's thread is writing just then (a process going down: that thread may be gone).
void FlushLog(bool jobs = false, bool wait = true);
// Runs job on the log's thread once every line logged before it is written: file work that must not hold the game
// thread (a state dump writes a file).
void PostLogJob(std::function<void()> job);
// Opens the log (Log.cxx): the last run's moves to sfxt.prev.log. DllMain calls it once, before any other thread of
// the sidecar runs; without a data dir the lines go nowhere.
void OpenLog();

// The sidecar's menu-side hooks (Match.cxx): fast boot (SFXT_FAST_BOOT, docs/design/online/FAST_BOOT.md), the menu
// pads' update, the dialog log; inside the sidecar's Detours transaction.
void AttachMenuHooks();
// The game layer's menu hooks (game/MenuFlow, game/VersusLaunch) in a HookSet of their own: once, after the sidecar's
// Detours transaction has committed.
void InstallGameMenuHooks();
// The title waits for Start this frame (its titleWait or vf38 state runs): fast boot arms its press. True while that
// press is still to come and the attract countdown is frozen.
bool FastBootAtTitle();

// The running SFTK.exe's build, or null for one not listed or still SteamStub-packed
// (its code is encrypted until it runs); then the sidecar hooks nothing.
const Build* DetectBuild();
extern const Build* g_build;

// RTTI class name of a polymorphic object (".?AV...").
const char* ClassName(const void* object);

} // namespace sfxt
