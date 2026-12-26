// The SFxT Ember sidecar (SfxtSidecar.dll), which the launcher injects into SFTK.exe: the process's composition root.
// DllMain, before the exe's entry point, opens the log (<data dir>\sfxt.log: SFXT_DATA_DIR, else %APPDATA%\sfxt;
// Instance.cxx), installs the crash record (CrashRecord) and the hang watchdog (HangWatch), serves the Ember SFxT Patch's files, applies the port base
// (multi-instance, console colours, the PS3/Vita guests), attaches the port base's own hooks (the instance's documents,
// the title's fast boot, the asset integrity check, the menus) and Ember's shell over the game's Direct3D 9 device, then
// hands battles to the rollback core: room matches to src/ember/RoomBattle (battle/NetplayBattle over battle/BattleStack),
// or, in a lab build under SFXT_SYNCTEST, every launched battle to the core's lab (src/lab/SyncTestLab). Each owner's hooks
// go in a transaction of their own, after the port base's.
//
// Not re-homed yet (they live here because DllMain is their only caller): the title-wait and integrity hooks, the battle
// owner's choice.

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <type_traits>
#include <variant>

#include <detours/detours.h>

#include "game/HookSet.hxx"
#include "game/ModulePlace.hxx"
#if SFXT_WITH_LAB
#include <optional>
#include <string>
#include <string_view>

#include "DevGrab.hxx"
#include "DevLaunch.hxx"
#include "ember/DevBridge.hxx"
#include "ember/DevRoom.hxx"
#include "ember/ForcedDesync.hxx"
#include "netplay/SettingsStore.hxx"
#include "lab/LabInstall.hxx"
#include "lab/NetplayLab.hxx"
#include "lab/DevFault.hxx"
#include "lab/PresentProbe.hxx"
#include "game/FrameLimiter.hxx"
#include "game/VersusLaunch.hxx"
#endif

#include "ConsoleColours.hxx"
#include "CostumeLicences.hxx"
#include "CrashRecord.hxx"
#include "Documents.hxx"
#include "GameData.hxx"
#include "HangWatch.hxx"
#include "Guests.hxx"
#include "Instance.hxx"
#include "OneGame.hxx"
#include "Sfxt.hxx"
#include "StartSignal.hxx"
#include "Version.hxx"
#include "patch/Redirect.hxx"
#include "game/PortAddresses.hxx"
#include "ember/EmberHost.hxx"
#include "ember/PlayerName.hxx"
#include "xlive/include/EmberSidecar.hxx"
#include "ember/RoomBattleInstall.hxx"
#include "ember/SfxtSettings.hxx"
#include "pads/GameImports.hxx"

#include "common/XInputLayerThread.hxx"

namespace sfxt {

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

// The developer switches outside the lab's battles (lab/LabOptions.hxx), read once; one not understood is logged and off.
const lab::DevSwitches& Dev() {
	static const lab::DevSwitches switches = [] {
		std::string why;
		lab::DevSwitches read = lab::ReadDevSwitches(&Switch, &why);
		if (!why.empty()) Log("lab: switches not understood, left off: %s", why.c_str());
		return read;
	}();
	return switches;
}

// What a lab build lends a room's match (lab/NetplayLab): SFXT_NETPLAY_BOT, this machine's side played by a bot;
// SFXT_LAB_FRAMES, the session's saves recorded; SFXT_PRESENT_PROBE, what each presented frame shows across a rollback;
// always, each battle's coverage line. The process's one, from the switches. (SFXT_DEV_DESYNC goes to the desync check
// directly: NetplayDevelopment below.)
lab::NetplayLab& ProcessNetplayLab() {
	static lab::NetplayLab netplayLab(Dev(), instance::DataDir(),
	                                  [](std::string_view line) { Log("%.*s", static_cast<int>(line.size()), line.data()); });
	return netplayLab;
}

battle::SaveWatch* WatchNetplaySaves(battle::GameBattle& game) {
	return ProcessNetplayLab().WatchSaves(game);
}

// Each presented frame, before Ember's tick (sfxte::SidecarLayer::framePump): the crash record's first-frame work, a
// developer's fault (SFXT_DEV_FAULT) when it is due.
void SidecarFrame() {
	crash::Frame();
	lab::DevFaultFrame(Dev().fault);
}

// Each finished frame (SidecarLayer::frameDrawn): the present probe's look (SFXT_PRESENT_PROBE), then the grab.
void FrameDrawn(IDirect3DDevice9* device) {
	const devgrab::FrameTag tag = lab::Presented();
	if (devgrab::On()) devgrab::Frame(device, tag);
}

bool WatchesFrames() {
	return Dev().presentProbe > 0 || devgrab::On();
}

sfxte::NetplayDevelopment NetplayDevelopment() {
	return {ProcessNetplayLab().Bot(), &WatchNetplaySaves, Dev().soundLines, &sfxte::TunePacingFromSwitch, &sfxte::RouteThroughDevProxy,
	        Dev().desyncFrom};
}

// What the sidecar lends Ember's host (EmberHost.hxx SidecarLayer), with the developer's switches of a lab build
// (docs/guides/DEV_SWITCHES.md): the dev room after each tick (SFXT_DEV_*), the picker's test folder (SFXT_ART_ROOT), a
// test copy's name (SFXT_NAME), the rigs' pick file (sfxt-pick.json beside the settings), the bridge's classes stood in
// for (SFXT_DEV_CLASSES).
sfxte::SidecarLayer Layer() {
	sfxte::SidecarLayer layer{&SidecarFrame, nullptr, WatchesFrames() ? &FrameDrawn : nullptr, &sfxte::TickDevRoom};
	wchar_t root[MAX_PATH];
	if (const DWORD n = GetEnvironmentVariableW(L"SFXT_ART_ROOT", root, MAX_PATH); n && n < MAX_PATH) layer.artRoot = root;
	char name[64];
	if (const DWORD n = GetEnvironmentVariableA("SFXT_NAME", name, sizeof name); n && n < sizeof name) layer.testName = name;
	layer.rigPickFile = std::filesystem::path(sf4e::netplay::SettingsStore::DefaultDirectory()) / L"sfxt-pick.json";
	if (sfxte::UseDevBridge(layer.testName)) layer.standInView = &sfxte::FillDevBridge;
	if (devlaunch::PressEnabled()) layer.menuPress = &devlaunch::MenuPress;
	return layer;
}

// The game's developer switches: the developer's Versus (SFXT_FORCE_*, command.txt), the harness's presses (SFXT_PRESS),
// a slow or fast clock (SFXT_LIMITER_SKEW_PPM, rung R5) and a forced desync (SFXT_DEV_DESYNC, the desync check's own seam).
void AddDevelopment() {
	devlaunch::Configure();
	SetMenuPadDevelopment(&devlaunch::PadFrame);
	if (const char* ppm = getenv("SFXT_LIMITER_SKEW_PPM")) game::SkewFrameLimiter(1.0 + atof(ppm) / 1e6);
	if (Dev().desyncFrom >= 0) sfxte::verification::ForceDesyncFrom(Dev().desyncFrom, Dev().desyncPart);
}
#else
BattleOwner ChooseBattleOwner() {
	return BattleOwner::RollbackCore;
}
void StartRollbackLab() {}
// A player build lends nothing of the lab's or the developer's.
sfxte::NetplayDevelopment NetplayDevelopment() {
	return {};
}
sfxte::SidecarLayer Layer() {
	return {&crash::Frame};
}
void AddDevelopment() {}
#endif

// The Ember SFxT Patch (docs/design/patch/EMBER_PATCH.md): the overlay's files are served in place of the game's from
// the first file the game opens (its file hooks, a HookSet of their own, committed here before anything reads a file).
// The launcher names the overlay (SFXT_PATCH_OVERLAY); else patch\overlay beside the sidecar. SFXT_PATCH=0 serves nothing.
void ServePatch(HINSTANCE self) {
	if (const char* off = getenv("SFXT_PATCH"); off && !atoi(off)) return;
	const std::wstring gameFolder = game::GameFolder();
	wchar_t overlay[MAX_PATH];
	const DWORD n = GetEnvironmentVariableW(L"SFXT_PATCH_OVERLAY", overlay, MAX_PATH);
	if (!n || n >= MAX_PATH) {
		GetModuleFileNameW(self, overlay, MAX_PATH);
		if (wchar_t* slash = wcsrchr(overlay, L'\\')) wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - overlay), L"patch\\overlay");
	}
	if (const char* log = getenv("SFXT_PATCH_LOG"); log && atoi(log)) // the first 200 served opens
		patch::SetRedirectLog([](const wchar_t* from, const wchar_t* to) { Log("patch: served %ls <- %ls", from, to); });
	static game::HookSet hooks;
	const size_t served = patch::AttachRedirect(hooks, gameFolder, overlay);
	const game::HookResult committed = served ? hooks.Commit() : game::HookResult{};
	if (!committed) patch::ClearRedirect(); // the game reads its own files then, and so does the fingerprint
	Log("patch: %zu files served from %ls%s%s", committed ? served : 0, overlay, committed ? "" : ": the file hooks did not go in, ",
	    committed ? "" : game::Describe(committed).c_str());
}

} // namespace

} // namespace sfxt

// Detours needs an export to accept the DLL for injection.
extern "C" __declspec(dllexport) void SfxtSidecar() {}

// xlive.dll's way to the player's name (xlive/include/EmberSidecar.hxx).
extern "C" __declspec(dllexport) unsigned __cdecl SfxtPlayerName(char* name, unsigned size) {
	static_assert(std::is_same_v<decltype(&SfxtPlayerName), xlive::sidecar::PlayerNameFn>);
	return sfxte::CopyPlayerName(name, size);
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID reserved) {
	using namespace sfxt;
	// The process ends: the lines still queued, unless the log's thread (ended by now) was writing when it stopped.
	if (reason == DLL_PROCESS_DETACH) {
		if (!reserved) guests::Restore(); // unloaded (FreeLibrary), not the process's end: the game's own bytes back
		FlushLog(false);
		return TRUE;
	}
	if (reason != DLL_PROCESS_ATTACH || DetourIsHelperProcess()) return TRUE;
	DetourRestoreAfterWith();
	OpenLog();
	Log("sidecar: data dir %s", instance::Utf8(instance::DataDir()).c_str());
	crash::Install();
	hang::Start(&sfxte::RoomBattlePhaseName);
	// One game per player (OneGame.hxx): the game keeps the claim its start made, so it outlives the launcher. No DLL is
	// loaded by it either.
	if (wchar_t several[2]; !GetEnvironmentVariableW(L"SFXT_INSTANCE", several, 2)) xlive::HoldOneGame(); // unset or empty
	ServePatch(self);
	// Which exe this is, once for the process (game::RunningExe), before any hook goes into the code detection reads.
	const auto* exe = std::get_if<game::ExeBuild>(&game::RunningExe());
	if (!exe) {
		Log("sidecar: %s: nothing hooked", game::Describe(std::get<game::DetectError>(game::RunningExe())));
		startsignal::Write(instance::DataDir(), startsignal::Signal::ExeUnknown, GetCurrentProcessId()); // the launcher ends the game and says so
		return TRUE;
	}
	Log("sidecar: SFxT Ember %s, %s build", SFXT_EMBER_VERSION, game::Name(*exe));
	// The controller layer (the library's common/XInputLayer): the game's pad imports before its entry point (its input
	// driver makes its DirectInput at its start), then the layer's thread, which reads the player's setting and starts SDL
	// off the game's thread. The game's exit stops it (EmberHost).
	if (pads::PatchGameImports()) {
		sf4e::gamepads::xinput_layer::StartLayer({&sfxte::settings::SavedControllerLayer, &pads::PhysicalPadConnected,
			[](const std::string& line) { Log("%s", line.c_str()); }});
	}
	const game::PortAddresses& port = game::PortAddressesFor(*exe);
	// Before the exe's entry point: the game reads its render-thread flag once, at its start (Instance.hxx).
	instance::DisableRenderingThread();
	instance::Apply(port.instance);
	colours::Apply(port.colours);             // before the exe's entry point builds the palette and the DLC colour map
	costumes::Apply(port.costumes);           // before the DLC manager fills the costume flags: every costume offered
	guests::Apply(guests::SitesFor(*exe));    // after the overlay's hooks (the gate files), before the title reads const.lua
	LoadRoster();                             // after the overlay's hooks (const.lua as the game reads it), before Ember reads the roster
	const BattleOwner owner = ChooseBattleOwner();
	// The port base's hooks, verified and committed together (game::HookSet: a game function must start with its row's
	// signature, a system function must have been found), kept for the process.
	static game::HookSet hooks;
	documents::Attach(hooks); // Ember's own save and the game's settings (Documents.hxx)
	g_titleWait = reinterpret_cast<TitleStateFn>(Rebase(port.boot.titleWait.va));
	hooks.Attach(reinterpret_cast<void**>(&g_titleWait), reinterpret_cast<void*>(&TitleWaitHook), "boot.titleWait", port.boot.titleWait.prologue);
	g_integrity = Rebase(port.boot.integrityCheck.va);
	hooks.Attach(reinterpret_cast<void**>(&g_integrity), reinterpret_cast<void*>(&IntegrityHook), "boot.integrityCheck",
		port.boot.integrityCheck.prologue);
	AttachMenuHooks(hooks, port);
	AddDevelopment();
	// Ember's shell over the game (src/ember/EmberHost): its overlay on the game's Direct3D 9 device, unless SFXT_OVERLAY=0, with
	// this sidecar's frame pump. SFXT_PRESENT_HOOK=0 leaves Present alone: the lab's way to the frame-end draw
	// (game/FrameLimiter).
	const char* overlayEnv = getenv("SFXT_OVERLAY");
	const char* presentEnv = getenv("SFXT_PRESENT_HOOK");
	const bool overlay = !overlayEnv || atoi(overlayEnv);
	sfxte::InstallEmber(hooks, Layer(), overlay, !presentEnv || atoi(presentEnv), instance::DataDir());
	if (const game::HookResult committed = hooks.Commit(); !committed) {
		// Nothing of the port base is hooked, and the rest needs it (the menus, the shell, the integrity check the guests
		// load through): the game runs as it is, with no guest, no Ember and no rollback core.
		guests::Withdraw("the sidecar's hooks did not go in");
		Log("sidecar loaded: image %p, the port base's hooks did not go in (%s): the game runs without Ember",
		    GetModuleHandleW(nullptr), game::Describe(committed).c_str());
		startsignal::Write(instance::DataDir(), startsignal::Signal::HooksFailed, GetCurrentProcessId());
		return TRUE;
	}
	InstallGameMenuHooks(); // game/MenuFlow, game/VersusLaunch and game/FrameLimiter: a HookSet of their own, after the port base's
	sfxte::StartEmberHelper(); // Ember's helper process, made while the game boots
	// The data fingerprint reads every gameplay file once: off the game's threads, through the file hooks attached above.
	// It runs once DllMain has returned.
	CloseHandle(CreateThread(nullptr, 0, [](void*) -> DWORD { return LogGameData(), 0; }, nullptr, 0, nullptr));
	Log("sidecar loaded: image %p, overlay %s, hooks ok, battles driven by %s", GetModuleHandleW(nullptr), overlay ? "on" : "off",
	    Describe(owner));
	startsignal::Write(instance::DataDir(), startsignal::Signal::Ready, GetCurrentProcessId()); // the launcher's heartbeat (StartSignal.hxx)
	// The core's hooks go in a transaction of their own, after the port base's.
	switch (owner) {
	case BattleOwner::RollbackCore: sfxte::InstallRoomBattles(&guests::ResetCaches, NetplayDevelopment(), instance::DataDir()); break;
	case BattleOwner::RollbackLab: StartRollbackLab(); break;
	}
	return TRUE;
}
