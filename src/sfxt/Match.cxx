// The sidecar's menu-side hooks that are not a match's: fast boot (FAST_BOOT.md), the menu pads' update (the pad log,
// Ember's hold, the boot's Start, the harness's presses), the dialogs and the main menu's ready line, and the game
// layer's menu hooks put together (game/MenuFlow, game/VersusLaunch: a match is theirs, docs/design/EMBER_MATCH_FLOW.md)
// with the frame end's (game/FrameLimiter).
//
// SFXT_PAD_LOG=1 logs menu pad changes. The developer's match (SFXT_FORCE_*) is DevLaunch.cxx's.
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "FastBoot.hxx"
#include "Sfxt.hxx"
#include "pads/PadRecord.hxx"
#include "game/GameLog.hxx"
#include "game/GameString.hxx"
#include "game/FrameLimiter.hxx"
#include "game/HookSet.hxx"
#include "game/MenuFlow.hxx"
#include "game/CustomizeData.hxx"
#include "game/CustomizeEditor.hxx"
#include "game/GemUnits.hxx"
#include "game/MenuPadHold.hxx"
#include "game/SaveManager.hxx"
#include "game/TrainingMode.hxx"
#include "game/TrainingPads.hxx"
#include "game/PortAddresses.hxx"
#include "game/VersusLaunch.hxx"

#include "common/XInputLayer.hxx"

namespace sfxt {
namespace {

using PadUpdateFn = void(__stdcall*)(BYTE* manager);
PadUpdateFn g_padUpdate;
bool g_padLog;

// Fast boot (FastBoot.hxx, FAST_BOOT.md §6). g_fastBootPress is done from the start when fast boot is off.
bool g_fastBoot, g_countdownFrozen;
fastboot::Press g_fastBootPress;
// The game's notices fast boot answers (FastBoot.hxx NoticeAnswer): the dialog manager that opened the one waiting. Behind
// a lock: DialogOpen was never proven to run on the pad update's thread.
std::mutex g_noticeAnswerLock;
fastboot::NoticeAnswer g_noticeAnswer;
const BYTE* g_dialogManager;

// Seconds since this process was created (the player's wait from the launcher's start).
double SecondsSinceStart() {
	FILETIME created, exited, kernel, user, now;
	if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return 0;
	GetSystemTimeAsFileTime(&now);
	auto ticks = [](const FILETIME& t) { return (static_cast<unsigned long long>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
	return static_cast<double>(ticks(now) - ticks(created)) / 1e7;
}

// H1, as one of MenuFlow's flow redirects: AutoSave's Next takes Opening's Next row (to Title, with its fades): no logos,
// no opening movie. Advertise leaving ends the boot's press.
std::optional<game::FlowRowName> FastBootRow(const game::FlowRowName& asked) {
	const std::string state(asked.state), kind(asked.kind), message(asked.message);
	if (fastboot::SkipsIntro(state.c_str(), kind.c_str(), message.c_str())) {
		if (static bool logged; !logged) {
			logged = true;
			Log("fastboot: AutoSave Next -> Title (logos, opening skipped)");
		}
		return game::FlowRowName{fastboot::kIntroSkip.message, fastboot::kIntroSkip.state, fastboot::kIntroSkip.kind};
	}
	if (g_fastBootPress.Pending()) switch (fastboot::LeavesAdvertise(state.c_str(), kind.c_str(), message.c_str())) {
		case fastboot::Leave::MainMenu:
			Log("fastboot: main menu after %.1f s (%d Start press%s)", SecondsSinceStart(), g_fastBootPress.Presses(),
			    g_fastBootPress.Presses() == 1 ? "" : "es");
			g_fastBootPress.Done();
			break;
		case fastboot::Leave::Invitation:
			Log("fastboot: invitation after %.1f s", SecondsSinceStart());
			g_fastBootPress.Done();
			break;
		case fastboot::Leave::No: break;
		}
	return std::nullopt;
}

// Menu pad entries (game/MenuPadHold.hxx): 4 x 56 bytes, dword [0] device, [1] held, [2] pressed this frame, [3]
// released, [4] pressed with key repeat.
constexpr size_t kPadEntry = 56, kPadWords = 14;

// Pad entry `entry` gets one press of `mask` this frame (held, pressed, repeat).
void Press(DWORD* entry, DWORD mask) {
	entry[1] |= mask;
	entry[2] |= mask;
	entry[4] |= mask;
}

// The pad manager's input devices (PortAddresses fastBoot.padDevices / padAssign): a getter of the static device list, and the
// assign PadPressed uses when an unassigned device presses (eax manager, ecx menu pad, stack device; ret 4).
// The getter returns a fixed address (C 0x7C9A40 `mov eax,11CB7FCh`, S 0x7CE650 `mov eax,11D1A24h`). The layout below
// is as mapped at that returned address: first, last, end of the Device* array. It is not asserted to be a stock VC9
// std::vector (that one can carry an allocator word ahead of _Myfirst); the fields start at the returned pointer.
struct GameDeviceList {
	void** first;
	void** last;
	void** end;
};
using PadDevicesFn = const GameDeviceList*(__cdecl*)();
PadDevicesFn g_padDevices;
uintptr_t g_padAssign;
// The pad manager the game's pad update was last handed, and the keyboard device whose buttons that update last saw
// pressed (null none): TakeLocalFightDevice gives the fight's local entry the keyboard when the player used one in
// Ember's menu.
BYTE* g_padManager;
void* g_pressedKeyboard;

void AssignPad(BYTE* manager, int pad, int device) {
	uintptr_t fn = g_padAssign;
	__asm {
		push device
		mov eax, manager
		mov ecx, pad
		call dword ptr [fn]
	}
}

// The RTTI class name of a polymorphic object (".?AV..."): its vftable's complete object locator (slot -1) names the
// type descriptor, whose name starts 8 bytes in.
const char* ClassName(const void* object) {
	const BYTE* col = reinterpret_cast<const BYTE*>((*reinterpret_cast<void** const*>(object))[-1]);
	const BYTE* typeDescriptor = *reinterpret_cast<const BYTE* const*>(col + 12);
	return reinterpret_cast<const char*>(typeDescriptor + 8);
}

// A device's own status, its vtable slot 7 (thiscall, no arguments): 0 when it can be read, -1 when not. PadDevice
// (an XInput slot) and DirectInputDevice ask the input manager for their slot (C 0x52E070 / 0x52EA10:
// `-(mgr->vf9(index) != 1)`, 1 = the last XInputGetState succeeded, C 0x580A00); the keyboards answer 0 (C 0x4BF1F0).
// Hex-Rays on the RTTI-named vtables of both builds (FAST_BOOT_CHECK.md): Steam S 0x52D7E0 / 0x52E130, keyboards S 0x511580.
bool DeviceConnected(void* device) {
	using StatusFn = int(__thiscall*)(void*);
	return reinterpret_cast<StatusFn>((*reinterpret_cast<void***>(device))[7])(device) == 0;
}

// A device's own pressed buttons, its vtable slot 9 (thiscall, no arguments): the call PadPressed makes on an unassigned
// device to find the one that pressed (C 0x7A5B10), and the call the pad update's own assignment scan makes.
uint32_t DevicePressed(void* device) {
	using PressedFn = int(__thiscall*)(void*);
	return static_cast<uint32_t>(reinterpret_cast<PressedFn>((*reinterpret_cast<void***>(device))[9])(device));
}

// Remembers the keyboard whose buttons are down: the first in the device list that reads pressed, as PadPressed's scan
// takes it (C 0x7A5B10). All the game's keyboards report connected, so this call is what tells the one a player types
// on (FAST_BOOT_CHECK.md's device lists: the presses show on the virtual keyboard devices, not the default one).
void NoticeKeyboardPress() {
	const GameDeviceList* list = g_padDevices ? g_padDevices() : nullptr;
	void* const* begin = list ? list->first : nullptr;
	void* const* end = list ? list->last : nullptr;
	const size_t count = begin && end > begin ? static_cast<size_t>(end - begin) : 0;
	for (size_t i = 0; i < count; ++i) {
		if (!begin[i] || !fastboot::KeyboardClass(ClassName(begin[i]))) continue;
		if (DevicePressed(begin[i])) {
			g_pressedKeyboard = begin[i];
			return;
		}
	}
}

// The device list index of the keyboard last seen pressed, -1 when none was or it has left the list (DirectInput
// enumeration shifts the later devices' positions when a device is plugged in).
int PressedKeyboardIndex() {
	const GameDeviceList* list = g_pressedKeyboard && g_padDevices ? g_padDevices() : nullptr;
	void* const* begin = list ? list->first : nullptr;
	void* const* end = list ? list->last : nullptr;
	const size_t count = begin && end > begin ? static_cast<size_t>(end - begin) : 0;
	for (size_t i = 0; i < count; ++i)
		if (begin[i] == g_pressedKeyboard) return static_cast<int>(i);
	return -1;
}

// The input driver makes its four XInput devices before any other (S 0x5806A0), and the device list adds the driver's
// devices in its order (S 0x7CE730), so the list's PadDevices at positions 0-3 are XInput slots 0-3.
constexpr char kXInputDevice[] = ".?AVPadDevice@QLOC@SFTK@XG@@";
bool PressedLast(size_t position, const char* className) {
	return position < 4 && static_cast<int>(position) == pads::PressedLast() && !strcmp(className, kXInputDevice);
}

// Menu pad 0 gets the device the player most likely holds (fastboot::PickDevice); -1 when there is none. Called on
// every armed title frame: nothing is picked until the controller layer has placed the pads (fastboot::PadsPlaced), and
// then only the device count is read each frame: the names, the log line and the assign happen once per new count
// (DirectInput can enumerate after the first title frame; an assign that left pad 0 without a device waits for the count
// to change rather than retrying every frame).
int GiveFirstPadADevice(BYTE* manager) {
	if (!g_padDevices || !g_padAssign) return -1;
	static fastboot::PadsPlaced placed;
	namespace layer = sf4e::gamepads::xinput_layer;
	if (!placed.Update(layer::LayerSettled(), layer::CurrentLayerState() == layer::LayerState::Placed, pads::Reads())) return -1;
	const GameDeviceList* list = g_padDevices();
	void* const* begin = list->first;
	void* const* end = list->last;
	const size_t count = begin && end > begin ? static_cast<size_t>(end - begin) : 0;
	static size_t triedCount = SIZE_MAX;
	if (count == triedCount) return -1;
	triedCount = count;
	std::vector<fastboot::Device> devices;
	for (size_t i = 0; i < count; ++i) {
		const char* className = begin[i] ? ClassName(begin[i]) : "";
		devices.push_back({className, begin[i] && DeviceConnected(begin[i]), PressedLast(i, className)});
	}
	const int device = fastboot::PickDevice(devices);
	std::string all;
	for (size_t i = 0; i < devices.size(); ++i)
		all += (i ? ", " : "") + std::to_string(i) + " " + devices[i].className + (devices[i].connected ? "" : " (not connected)") +
		       (devices[i].pressedLast ? " (pressed last)" : "");
	Log("fastboot: no menu pad has a device; pad 0 gets device %d of [%s]", device, all.c_str());
	if (device >= 0) AssignPad(manager, 0, device);
	return device;
}

// H2: the boot's Start, on the first pad with a device, for one frame (held, pressed, repeat), the way a player's
// press reaches the title. The title's own code then makes that pad the controller and starts the save load. At the
// first title no pad has a device (the game gives one to the pad a device's Start reaches), so pad 0 gets one first.
void FastBootPress(BYTE* manager) {
	if (!g_fastBootPress.Armed()) return;
	auto* entry = reinterpret_cast<DWORD*>(manager);
	int devices[4];
	for (int i = 0; i < 4; ++i) devices[i] = static_cast<int>(entry[i * kPadEntry / 4]);
	int pad = fastboot::PickPad(devices);
	if (pad < 0 && GiveFirstPadADevice(manager) >= 0 && static_cast<int>(entry[0]) >= 0) pad = 0;
	if (pad < 0) return; // no device yet: armed until one shows
	Press(entry + pad * kPadEntry / 4, fastboot::kStartButton);
	g_fastBootPress.Taken();
	Log("fastboot: Start at the title (pad %d, device %d, press %d)", pad, static_cast<int>(entry[pad * kPadEntry / 4]), g_fastBootPress.Presses());
}

// The waiting notice's box as the dialog manager shows it (NOTICES.md 2): manager +0x0C the shown window (+0x48 its
// state, 3 idle and reading the pads; +0x64 its handle), +0x14 the manager's step (0 idle, 2 shown). Idle: ours is the
// one shown and reads the pads; gone: the manager has no dialog at all.
fastboot::Box NoticeBox() {
	const auto field = [](const BYTE* at, size_t offset) { return *reinterpret_cast<const uint32_t*>(at + offset); };
	const auto* window = reinterpret_cast<const BYTE*>(static_cast<uintptr_t>(field(g_dialogManager, 0x0C)));
	const uint32_t step = field(g_dialogManager, 0x14);
	if (step == 0) return fastboot::Box::Gone;
	return step == 2 && window && field(window, 0x64) == g_noticeAnswer.Handle() && field(window, 0x48) == 3 ? fastboot::Box::Idle
	                                                                                                     : fastboot::Box::Opening;
}

// The waiting notice's answer (FastBoot.hxx NoticeAnswer), on the first pad with a device (the one that pressed Start).
void AnswerNotice(BYTE* manager) {
	std::lock_guard<std::mutex> hold(g_noticeAnswerLock);
	if (!g_noticeAnswer.Waiting()) return;
	const uint32_t press = g_noticeAnswer.Frame(NoticeBox());
	if (!press) return;
	auto* entry = reinterpret_cast<DWORD*>(manager);
	int devices[4];
	for (int i = 0; i < 4; ++i) devices[i] = static_cast<int>(entry[i * kPadEntry / 4]);
	const int pad = fastboot::PickPad(devices);
	if (pad < 0) return;
	Press(entry + pad * kPadEntry / 4, press);
	Log("fastboot: notice %s answered: %s (pad %d, press %d)", g_noticeAnswer.Current()->id, g_noticeAnswer.Current()->what, pad,
	    g_noticeAnswer.Presses());
}

// A lab build's work on the menu pads each update (SetMenuPadDevelopment), null in a player build.
void (*g_padDevelopment)(DWORD* entries);

void __stdcall PadUpdateHook(BYTE* manager) {
	g_padUpdate(manager);
	g_padManager = manager;
	NoticeKeyboardPress();
	auto* entry = reinterpret_cast<DWORD*>(manager);
	if (g_padLog) {
		static DWORD last[4][kPadWords];
		for (int i = 0; i < 4; ++i) {
			DWORD* e = entry + i * kPadEntry / 4;
			if (!memcmp(e, last[i], sizeof last[i])) continue;
			memcpy(last[i], e, sizeof last[i]);
			Log("pad %d: dev %d held %08lx pressed %08lx released %08lx %08lx %08lx %08lx %08lx", i, e[0], e[1], e[2], e[3], e[4], e[5],
			    e[6], e[7]);
		}
	}
	game::ApplyMenuPadHold(reinterpret_cast<uint32_t*>(entry)); // Ember's menu, or a main menu a room locks
	FastBootPress(manager); // after the hold: the boot's press goes ahead while an overlay is open
	AnswerNotice(manager);
	if (g_padDevelopment) g_padDevelopment(entry); // a lab build's: the harness's presses, the developer's Versus
	game::MenuPadsUpdated(reinterpret_cast<uint32_t*>(entry)); // entering Versus, and Start masked in an Ember battle
}

// The game's notices (NOTICES.md): the id of every dialog DialogOpen opens since the last main menu line, for the main
// menu's ready line. Behind a lock: DialogOpen was never proven to run on the pad update's thread.
std::mutex g_noticeLock;
std::string g_dialogsSeen;

// Advertise::Title vf38 (a user is signed in): it waits for Start as titleWait does, without a countdown.
using TitleStateFn = void(__fastcall*)(void* title, void* edx, void* slot);
TitleStateFn g_titlePressWait;
void __fastcall TitlePressWaitHook(void* title, void* edx, void* slot) {
	FastBootAtTitle();
	g_titlePressWait(title, edx, slot);
}

// H4: every dialog the game opens, by id (ID_DLG_SRG_0102 "create new save data?", ID_DLG_DLC_0000, ...), for the
// e2e harness, the first-start checks and the notices. Thiscall on the dialog manager with 12 stack arguments (ret
// 30h): the dialog's type (its buttons in the low byte), the id, ...; it returns the dialog's handle.
using DialogOpenFn = uint32_t(__fastcall*)(void* self, void* edx, uintptr_t type, const BYTE* id, uintptr_t a3, uintptr_t a4, uintptr_t a5,
                                           uintptr_t a6, uintptr_t a7, uintptr_t a8, uintptr_t a9, uintptr_t a10, uintptr_t a11, uintptr_t a12);
DialogOpenFn g_dialogOpen;
uint32_t __fastcall DialogOpenHook(void* self, void* edx, uintptr_t type, const BYTE* id, uintptr_t a3, uintptr_t a4, uintptr_t a5,
                                   uintptr_t a6, uintptr_t a7, uintptr_t a8, uintptr_t a9, uintptr_t a10, uintptr_t a11, uintptr_t a12) {
	const std::string name = id ? std::string(game::ViewOf(id)) : std::string();
	if (id) Log("dialog: %s", name.c_str());
	const uint32_t handle = g_dialogOpen(self, edx, type, id, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12);
	if (const fastboot::Notice* notice = g_fastBoot && id ? fastboot::KnownNotice(name, static_cast<unsigned>(type)) : nullptr) {
		std::lock_guard<std::mutex> hold(g_noticeAnswerLock);
		g_dialogManager = static_cast<const BYTE*>(self);
		g_noticeAnswer.Opened(*notice, handle);
		Log("fastboot: notice %s to answer: %s (handle %u)", name.c_str(), notice->what, handle);
	}
	if (id) {
		std::lock_guard<std::mutex> hold(g_noticeLock);
		if (!g_dialogsSeen.empty()) g_dialogsSeen += ", ";
		g_dialogsSeen += name;
	}
	return handle;
}

// MenuFlow's: a main menu takes input (its notices are done).
void MainMenuTakesInput() {
	std::string seen;
	{
		std::lock_guard<std::mutex> hold(g_noticeLock);
		seen = g_dialogsSeen.empty() ? "none" : std::move(g_dialogsSeen);
		g_dialogsSeen.clear();
	}
	Log("menu: the main menu takes input, %.1f s after the start (dialogs since the last main menu: %s)", SecondsSinceStart(), seen.c_str());
}

void AttachFastBoot(game::HookSet& hooks, const game::PortAddresses::FastBoot& sites) {
	g_fastBoot = fastboot::Enabled(getenv("SFXT_FAST_BOOT"));
	Log("fastboot: %s", g_fastBoot ? "on" : "off");
	// The pad manager's device list and assign serve fast boot's pick and a room match's device (TakeLocalFightDevice),
	// so they go in with or without fast boot.
	g_padDevices = reinterpret_cast<PadDevicesFn>(Rebase(sites.padDevices.va));
	g_padAssign = Rebase(sites.padAssign.va);
	if (!g_fastBoot) {
		g_fastBootPress.Done();
		return;
	}
	g_titlePressWait = reinterpret_cast<TitleStateFn>(Rebase(sites.titlePressWait.va));
	hooks.Attach(reinterpret_cast<void**>(&g_titlePressWait), reinterpret_cast<void*>(&TitlePressWaitHook), "fastBoot.titlePressWait",
		sites.titlePressWait.prologue);
	switch (fastboot::FreezeCountdown(reinterpret_cast<uint8_t*>(Rebase(sites.countdown.va)))) {
	case fastboot::Countdown::Frozen:
	case fastboot::Countdown::AlreadyFrozen:
		g_countdownFrozen = true;
		Log("fastboot: title countdown frozen (no attract demo)");
		break;
	case fastboot::Countdown::Unknown: Log("fastboot: countdown bytes differ, demo not disabled"); break;
	case fastboot::Countdown::PatchFailed: Log("fastboot: countdown patch failed (error %lu), demo not disabled", GetLastError()); break;
	}
}

} // namespace

bool FastBootAtTitle() {
	if (!g_fastBoot) return false;
	g_fastBootPress.AtTitle();
	return g_fastBootPress.Pending() && g_countdownFrozen;
}

// The player's device for the fight's local menu pad entry 0: the keyboard this update saw pressed when Ember's menu
// was last moved with one, else `padDevice` (an XInput slot, and the game lists XInput slots 0-3 first). Assigned only
// when it differs from the entry's device; `padDevice` -1 and no keyboard press leave the entry alone.
void TakeLocalFightDevice(bool keyboardWasLast, int padDevice) {
	if (!g_padManager || !g_padAssign) return;
	auto* entry = reinterpret_cast<DWORD*>(g_padManager);
	const int held = static_cast<int>(entry[0]);
	const int used = keyboardWasLast ? PressedKeyboardIndex() : padDevice;
	const int device = fastboot::LocalFightDevice(used, held);
	if (device < 0) {
		if (keyboardWasLast) Log("pad: no keyboard press seen; the fight's pad entry 0 stays device %d", held);
		return;
	}
	AssignPad(g_padManager, 0, device);
	Log("pad: the fight's pad entry 0 takes device %d (was %d, %s)", device, held, keyboardWasLast ? "the menu's keyboard" : "the menu's pad");
}

void AttachMenuHooks(game::HookSet& hooks, const game::PortAddresses& port) {
	g_padLog = getenv("SFXT_PAD_LOG") != nullptr;
	g_padUpdate = reinterpret_cast<PadUpdateFn>(Rebase(port.boot.padUpdate.va));
	hooks.Attach(reinterpret_cast<void**>(&g_padUpdate), reinterpret_cast<void*>(&PadUpdateHook), "boot.padUpdate", port.boot.padUpdate.prologue);
	AttachFastBoot(hooks, port.fastBoot);
	// The dialog log (FAST_BOOT.md H4) and the notices: always.
	g_dialogOpen = reinterpret_cast<DialogOpenFn>(Rebase(port.fastBoot.dialogOpen.va));
	hooks.Attach(reinterpret_cast<void**>(&g_dialogOpen), reinterpret_cast<void*>(&DialogOpenHook), "fastBoot.dialogOpen",
		port.fastBoot.dialogOpen.prologue);
}

void SetMenuPadDevelopment(void (*padFrame)(DWORD* entries)) {
	g_padDevelopment = padFrame;
}

void InstallGameMenuHooks() {
	game::SetGameLog([](const char* line) { Log("%s", line); });
	const auto* exe = std::get_if<game::ExeBuild>(&game::RunningExe());
	if (!exe) {
		Log("menu: no game menu hooks: %s", game::Describe(std::get<game::DetectError>(game::RunningExe())));
		return;
	}
	static game::HookSet hooks;
	const game::BattleAddresses& addresses = *game::BattleAddressesFor(*exe);
	game::InstallSaveManager(addresses); // the save data manager every save read starts from
	game::InstallMenuFlow(hooks, addresses, &MainMenuTakesInput);
	game::InstallVersusLaunch(hooks, addresses);
	game::InstallTrainingMode(hooks, addresses); // the game's Training without menus (docs/design/EMBER_TRAINING.md)
	game::InstallTrainingPads(hooks, addresses); // the Training battle's pads for Ember's lab
	game::InstallFrameLimiter(hooks, addresses); // the frame end's one owner, for every battle owner (Sidecar.cxx)
	game::InstallCustomizeData(hooks, addresses);   // the custom colours in the save (docs/design/EMBER_COSTUMES.md)
	game::InstallCustomizeEditor(hooks, addresses); // the Customize editor Ember drives
	game::InstallGemUnits(addresses);               // the gem units in the save (docs/design/EMBER_GEMS.md)
	if (g_fastBoot) game::AddFlowRedirect({&FastBootRow});
	const game::HookResult committed = hooks.Commit();
	if (!committed) {
		Log("menu: the game menu hooks did not go in (%s): no main menu, no Versus launch, no frame end", game::Describe(committed).c_str());
		return;
	}
	Log("menu: the game menu hooks are in (%s build); Versus launches %s", game::Name(*exe),
		game::VersusLaunchAvailable() ? "available" : "NOT available");
}

} // namespace sfxt
