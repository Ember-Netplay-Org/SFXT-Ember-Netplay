// The SFxT Ember sidecar (SfxtSidecar.dll), which the launcher injects into SFTK.exe: the process's composition root.
// DllMain, before the exe's entry point, opens the log (<data dir>\sfxt.log: SFXT_DATA_DIR, else %APPDATA%\sfxt;
// Instance.cxx), installs the crash and hang loggers, serves the Ember SFxT Patch's files, applies the port base
// (multi-instance, console colours, the PS3/Vita guests), attaches the port base's own hooks (the instance's documents,
// the title's fast boot, the asset integrity check, the menus) and Ember's shell over the game's Direct3D 9 device, then
// hands battles to the rollback core: room matches to src/ember/RoomBattle (battle/NetplayBattle over battle/BattleStack),
// or, in a lab build under SFXT_SYNCTEST, every launched battle to the core's lab (src/lab/SyncTestLab). Each owner's hooks
// go in a transaction of their own, after the port base's.
//
// Not re-homed yet (they live here because DllMain is their only caller): the crash, purecall and hang loggers, the
// title-wait and integrity hooks, the battle owner's choice.

#include <windows.h>

#include <intrin.h>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>

#include <detours/detours.h>
#if SFXT_WITH_LAB
#include <optional>
#include <string>
#include <string_view>

#include "lab/LabInstall.hxx"
#include "lab/NetplayBot.hxx"
#include "lab/NetplayRecord.hxx"
#include "lab/PresentProbe.hxx"
#include "game/VersusLaunch.hxx"
#endif

#include "ConsoleColours.hxx"
#include "DevGrab.hxx"
#include "Documents.hxx"
#include "GameData.hxx"
#include "Guests.hxx"
#include "Instance.hxx"
#include "OneGame.hxx"
#include "OnlineBuild.hxx"
#include "Sfxt.hxx"
#include "Version.hxx"
#include "patch/Redirect.hxx"
#include "ember/EmberHost.hxx"
#include "ember/RoomBattleInstall.hxx"
#include "game/BattleDriver.hxx"
#include "game/ModulePlace.hxx"

namespace sfxt {

using game::Where; // "module+offset" for the crash log (game/ModulePlace.hxx)

namespace {

// The title waits for Start: fast boot arms its press there (FastBootAtTitle).
using TitleStateFn = void(__fastcall*)(void* title, void* edx, void* slot);
TitleStateFn g_titleWait;
void __fastcall TitleWaitHook(void* title, void* edx, void* slot) {
	FastBootAtTitle();
	g_titleWait(title, edx, slot);
}

// The game checks each character's regulation files (path in eax, character code std::string
// in esi, extension in edi) by hashing a fresh read against a table that has no entries for
// the PS3/Vita characters whose files ship anyway: BLC (Kuro), CMG (Cole), WHC (Toro). Any
// load of them (the attract demo picks at random) failed the check and the game quit
// ("Error when loading assets"). The real load reads the file separately afterwards.
// MGM (Mega Man) and PCM (Pac-Man) have entries, with the PC data's checksums; GUESTS lets them
// through too rather than list the Complete PC Fix's: the game data fingerprint (GameData.cxx) hashes every guest
// file already (manifest class gameplay), and a data update would change those checksums.
uintptr_t g_integrity;

bool __stdcall Unlisted(const BYTE* code) {
	const size_t size = *reinterpret_cast<const size_t*>(code + 0x10), capacity = *reinterpret_cast<const size_t*>(code + 0x14);
	const char* chars = capacity < 16 ? reinterpret_cast<const char*>(code) : *reinterpret_cast<const char* const*>(code);
	for (const char* unlisted : {"BLC", "CMG", "WHC", "MGM", "PCM"})
		if (size == 3 && !memcmp(chars, unlisted, 3)) {
			if (static int logged; logged++ < 8)
				Log("assets: %s %s (PS3/Vita character), allowed", unlisted,
				    unlisted[0] == 'M' || unlisted[0] == 'P' ? "not checked against the PC data's integrity entries" : "has no integrity entry");
			return true;
		}
	return false;
}

__declspec(naked) void IntegrityHook() {
	__asm {
		push ecx
		push edx
		push eax
		push esi
		call Unlisted
		test al, al
		pop eax
		pop edx
		pop ecx
		jz check
		mov eax, 1
		ret
	check:
		jmp dword ptr [g_integrity]
	}
}

// Access violations (first chance, so also ones the game handles) with the module
// addresses found on the stack: the crash log WER does not keep for us.
// ponytail: raw stack scan, not a real unwind; enough to see which code called in.
void LogStack(const CONTEXT& c);

// R6025: the CRT calls this from _purecall (no frame of its own), so the return address
// past ours is the code that called a pure virtual, mostly on an object already destroyed.
void __cdecl PurecallLogger() {
	CONTEXT c{};
	RtlCaptureContext(&c);
	char at[160];
	Where(static_cast<uintptr_t*>(_AddressOfReturnAddress())[1], at, sizeof at);
	Log("crash: pure virtual call from %s, thread %lu", at, GetCurrentThreadId());
	LogStack(c);
	FlushLog(); // the CRT ends the process next
}

// Each presented frame, before Ember's tick (sfxte::SidecarLayer::framePump): the first one puts PurecallLogger in the
// CRT's encoded _purecall slot, after the CRT's own startup (which runs after DllMain) has written it.
void SidecarFrame() {
	static const bool purecallSet = [] {
		*reinterpret_cast<void**>(Rebase(g_build->purecallHandler)) = EncodePointer(reinterpret_cast<void*>(PurecallLogger));
		return true;
	}();
	(void)purecallSet;
}

LONG CALLBACK CrashLogger(EXCEPTION_POINTERS* info) {
	static int logged;
	if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || logged >= 4) return EXCEPTION_CONTINUE_SEARCH;
	++logged;
	char at[160];
	Where(reinterpret_cast<uintptr_t>(info->ExceptionRecord->ExceptionAddress), at, sizeof at);
	const CONTEXT& c = *info->ContextRecord;
	Log("crash: access violation at %s (%s %08lx), thread %lu, eax %08lx ebx %08lx ecx %08lx edx %08lx esi %08lx edi %08lx ebp %08lx esp %08lx",
	    at, info->ExceptionRecord->ExceptionInformation[0] ? "write" : "read",
	    static_cast<unsigned long>(info->ExceptionRecord->ExceptionInformation[1]), GetCurrentThreadId(), c.Eax, c.Ebx, c.Ecx, c.Edx, c.Esi,
	    c.Edi, c.Ebp, c.Esp);
	LogStack(c);
	FlushLog(); // on disk before the crash handler takes the process
	return EXCEPTION_CONTINUE_SEARCH;
}

// A game thread stuck inside one System::Update for 5 s is logged once per stall with its registers
// and stack, as a crash is. Not between updates: the result screen, menus and loading run none. The battle driver's
// update hook keeps the heartbeat (game::Beat), whoever drives the battle.
constexpr int kStackWords = 2048; // the stack scanned for code addresses, from esp

// The words on a thread's stack from esp up to the stack's end, at most kStackWords: how many.
int StackWords(const CONTEXT& c, const DWORD*& stack) {
	stack = reinterpret_cast<const DWORD*>(c.Esp);
	MEMORY_BASIC_INFORMATION region{};
	if (!VirtualQuery(stack, &region, sizeof region)) return 0;
	auto* end = reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(region.BaseAddress) + region.RegionSize);
	return static_cast<int>((std::min)(static_cast<ptrdiff_t>(kStackWords), end - stack));
}

void LogStackWords(const DWORD* stack, int words);

DWORD WINAPI HangWatchdog(void*) {
	static DWORD copied[kStackWords]; // only this thread uses it
	const game::UpdateBeat& beat = game::Beat();
	HANDLE gameThread = nullptr;
	for (long last = -1, still = 0;; Sleep(1000)) {
		const long now = beat.begun;
		if (now != last || now == 0 || !beat.inside) { last = now; still = 0; continue; }
		if (++still != 5) continue;
		if (!gameThread) gameThread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, beat.thread);
		if (!gameThread) continue;
		CONTEXT c{};
		c.ContextFlags = CONTEXT_FULL;
		if (SuspendThread(gameThread) == static_cast<DWORD>(-1)) continue;
		// Only the registers and a copy of the stack while it is suspended: nothing that takes a lock (the log's queue,
		// the heap, the loader's) the game thread may hold. The lines come after it runs again.
		const bool got = GetThreadContext(gameThread, &c) != 0;
		const DWORD* stack = nullptr;
		const int words = got ? StackWords(c, stack) : 0;
		if (words) memcpy(copied, stack, words * sizeof(DWORD));
		ResumeThread(gameThread);
		if (!got) continue;
		char at[160] = "";
		Where(c.Eip, at, sizeof at);
		Log("hang: game thread stuck at %s for 5 s, eax %08lx ebx %08lx ecx %08lx edx %08lx esi %08lx edi %08lx ebp %08lx esp %08lx",
		    at, c.Eax, c.Ebx, c.Ecx, c.Edx, c.Esi, c.Edi, c.Ebp, c.Esp);
		LogStackWords(copied, words);
	}
}

void LogStack(const CONTEXT& c) {
	const DWORD* stack = nullptr;
	LogStackWords(stack, StackWords(c, stack));
}

void LogStackWords(const DWORD* stack, int words) {
	char at[160];
	for (int i = 0, shown = 0; i < words && shown < 24; ++i) {
		MEMORY_BASIC_INFORMATION code{};
		if (!VirtualQuery(reinterpret_cast<void*>(stack[i]), &code, sizeof code) || !(code.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE)))
			continue;
		Where(stack[i], at, sizeof at);
		Log("  [esp+%x] %s", i * 4, at);
		++shown;
	}
}

// Who drives the battles of this process, decided once (ChooseBattleOwner) and nowhere else:
//   RollbackCore  the default: the rollback core plays room matches (src/ember/RoomBattle over battle/NetplayBattle, its
//                 hooks in one transaction after the port base's); every other battle runs the game's own update
//   RollbackLab   SFXT_SYNCTEST in a lab build: the core's in-game lab (src/lab/SyncTestLab)
enum class BattleOwner { RollbackCore, RollbackLab };

const char* Describe(BattleOwner owner) {
	switch (owner) {
	case BattleOwner::RollbackCore: return "the rollback core";
	case BattleOwner::RollbackLab: return "the rollback core's lab";
	}
	return "?";
}

#if SFXT_WITH_LAB
const char* Switch(const char* name) {
	return getenv(name);
}

BattleOwner ChooseBattleOwner() {
	return lab::SyncTestRequested(&Switch) ? BattleOwner::RollbackLab : BattleOwner::RollbackCore;
}

// The lab lives for the process; the game's lab battle is the developer's launched Versus (SFXT_FORCE_PICKS, DevLaunch).
void StartRollbackLab() {
	std::string why;
	const std::optional<lab::LabOptions> options = lab::ReadLabOptions(&Switch, &why);
	if (!options) {
		Log("lab: not started (%s): battles run the game's own update", why.c_str());
		return;
	}
	const auto log = [](std::string_view line) { Log("%.*s", static_cast<int>(line.size()), line.data()); };
	if (!lab::InstallSyncTestLab(*options, log, &game::TakeLaunchedBattle, &guests::ResetCaches, instance::DataDir(), &why))
		Log("lab: not installed (%s): battles run the game's own update", why.c_str());
}

// What a lab build lends a room's match: SFXT_NETPLAY_BOT, this machine's side played by a bot; SFXT_LAB_FRAMES, the
// session's saves recorded; SFXT_PRESENT_PROBE, what each presented frame shows across a rollback (lab/PresentProbe).
battle::SaveWatch* NetplayRecord(battle::GameBattle& game) {
	std::string why;
	const auto log = [](std::string_view line) { Log("%.*s", static_cast<int>(line.size()), line.data()); };
	battle::SaveWatch* watch = lab::NetplayRecordFromSwitches(game, instance::DataDir(), log, &why);
	if (!why.empty()) Log("netplay: no frame record (%s)", why.c_str());
	return lab::PresentProbeFromSwitch(game, watch, instance::DataDir(), log);
}

// SFXT_PRESENT_PROBE: every presented frame goes past the probe, which tags the developer's grabs.
devgrab::FrameTag PresentedTag() {
	const lab::PresentTag tag = lab::Presented();
	return {static_cast<std::uint32_t>(tag.present), tag.shown, tag.spawnClock};
}

devgrab::Tagger FrameTagger() {
	const char* on = getenv("SFXT_PRESENT_PROBE");
	return on && atoi(on) ? &PresentedTag : nullptr;
}

sfxte::NetplayDevelopment NetplayDevelopment() {
	std::string why;
	battle::PadSource* bot = lab::NetplayBotFromSwitch(getenv("SFXT_NETPLAY_BOT"), &why);
	if (!why.empty()) Log("netplay: no bot (%s)", why.c_str());
	return {bot, &NetplayRecord};
}
#else
BattleOwner ChooseBattleOwner() {
	return BattleOwner::RollbackCore;
}
void StartRollbackLab() {}
sfxte::NetplayDevelopment NetplayDevelopment() {
	return {};
}
devgrab::Tagger FrameTagger() {
	return nullptr;
}
#endif

// The Ember SFxT Patch (docs/design/patch/EMBER_PATCH.md): the overlay's files are served in place of the game's from
// the first file the game opens. The launcher names the overlay (SFXT_PATCH_OVERLAY); else patch\overlay beside the
// sidecar. SFXT_PATCH=0 serves nothing.
void ServePatch(HINSTANCE self) {
	if (const char* off = getenv("SFXT_PATCH"); off && !atoi(off)) return;
	wchar_t game[MAX_PATH], overlay[MAX_PATH];
	GetModuleFileNameW(nullptr, game, MAX_PATH);
	if (wchar_t* slash = wcsrchr(game, L'\\')) *slash = 0;
	const DWORD n = GetEnvironmentVariableW(L"SFXT_PATCH_OVERLAY", overlay, MAX_PATH);
	if (!n || n >= MAX_PATH) {
		GetModuleFileNameW(self, overlay, MAX_PATH);
		if (wchar_t* slash = wcsrchr(overlay, L'\\')) wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - overlay), L"patch\\overlay");
	}
	if (const char* log = getenv("SFXT_PATCH_LOG"); log && atoi(log)) // the first 200 served opens
		patch::SetRedirectLog([](const wchar_t* from, const wchar_t* to) { Log("patch: served %ls <- %ls", from, to); });
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	const size_t served = patch::AttachRedirect(game, overlay);
	const LONG error = DetourTransactionCommit();
	if (error) patch::ClearRedirect(); // the game reads its own files then, and so does the fingerprint
	Log("patch: %zu files served from %ls%s", served, overlay, served && error ? " (hooks FAILED)" : "");
}

} // namespace

} // namespace sfxt

// Detours needs an export to accept the DLL for injection.
extern "C" __declspec(dllexport) void SfxtSidecar() {}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID reserved) {
	using namespace sfxt;
	// The process ends: the lines still queued, unless the log's thread (ended by now) was writing when it stopped.
	if (reason == DLL_PROCESS_DETACH) {
		if (!reserved) guests::Restore(); // unloaded (FreeLibrary), not the process's end: the game's own bytes back
		FlushLog(false, false);
		return TRUE;
	}
	if (reason != DLL_PROCESS_ATTACH || DetourIsHelperProcess()) return TRUE;
	DetourRestoreAfterWith();
	OpenLog();
	Log("sidecar: data dir %s", instance::Utf8(instance::DataDir()).c_str());
	AddVectoredExceptionHandler(1, CrashLogger);
	CloseHandle(CreateThread(nullptr, 0, HangWatchdog, nullptr, 0, nullptr));
	// One game per player (OneGame.hxx): the game keeps the claim its start made, so it outlives the launcher. No DLL is
	// loaded by it either.
	if (wchar_t several[2]; !GetEnvironmentVariableW(L"SFXT_INSTANCE", several, 2)) xlive::HoldOneGame(); // unset or empty
	ServePatch(self);
	g_build = DetectBuild();
	if (!g_build) {
		Log("sidecar: unsupported SFTK.exe build (or still SteamStub-packed), nothing hooked");
		return TRUE;
	}
	Log("sidecar: SFxT Ember %s, %s build", SFXT_EMBER_VERSION, g_build->name);
	// Before the exe's entry point: the game reads its render-thread flag once, at its start (Instance.hxx).
	instance::DisableRenderingThread();
	if (const OnlineBuild* online = FindOnlineBuild(g_build->name)) {
		instance::Apply(*online);
		colours::Apply(*online); // before the exe's entry point builds the palette and the DLC colour map
		guests::Apply(*online);  // after the overlay's hooks (the gate files), before the title reads const.lua
	}
	else Log("sidecar: no online addresses for the %s build; multi-instance and save xuid left as they are", g_build->name);
	const BattleOwner owner = ChooseBattleOwner();
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	documents::Attach(); // SFXT_DOCUMENTS=instance: the instance's own saves and config (UNLOCK, SAVES.md recipe A)
	g_titleWait = reinterpret_cast<TitleStateFn>(Rebase(g_build->titleWait));
	DetourAttach(reinterpret_cast<PVOID*>(&g_titleWait), reinterpret_cast<PVOID>(TitleWaitHook));
	g_integrity = Rebase(g_build->integrityCheck);
	DetourAttach(reinterpret_cast<PVOID*>(&g_integrity), reinterpret_cast<PVOID>(IntegrityHook));
	AttachMenuHooks();
	// Ember's shell over the game (src/ember/EmberHost): its overlay on the game's Direct3D 9 device, unless SFXT_OVERLAY=0, with
	// this sidecar's frame pump. SFXT_PRESENT_HOOK=0 leaves Present alone: the lab's way to the frame-end draw
	// (game/FrameLimiter).
	const char* overlayEnv = getenv("SFXT_OVERLAY");
	const char* presentEnv = getenv("SFXT_PRESENT_HOOK");
	const bool overlay = !overlayEnv || atoi(overlayEnv);
	const bool hooked = sfxte::InstallEmber({&SidecarFrame, nullptr, devgrab::Hook(FrameTagger())}, overlay, !presentEnv || atoi(presentEnv));
	LONG error = DetourTransactionCommit();
	InstallGameMenuHooks(); // game/MenuFlow, game/VersusLaunch and game/FrameLimiter: a transaction of their own, after the sidecar's
	// The guests' Mega Man and Pac-Man load through IntegrityHook: without the hooks, no guest (I10), before the
	// fingerprint below reads the state.
	if (error) guests::Withdraw("the sidecar's hooks did not go in");
	// The data fingerprint reads every gameplay file once: off the game's threads, through the file hooks attached above.
	// It runs once DllMain has returned.
	CloseHandle(CreateThread(nullptr, 0, [](void*) -> DWORD { return LogGameData(), 0; }, nullptr, 0, nullptr));
	Log("sidecar loaded: image %p, overlay %s, hook %s, battles driven by %s", GetModuleHandleW(nullptr),
	    !overlay ? "off" : hooked ? "on" : "FAILED", error ? "FAILED" : "ok", Describe(owner));
	// The core's hooks go in a transaction of their own, after the port base's.
	switch (owner) {
	case BattleOwner::RollbackCore: sfxte::InstallRoomBattles(&guests::ResetCaches, NetplayDevelopment()); break;
	case BattleOwner::RollbackLab: StartRollbackLab(); break;
	}
	return TRUE;
}
