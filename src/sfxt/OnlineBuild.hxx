#pragma once

#include <cstdint>

// Addresses the sidecar's instance, battle, boot and notice code needs, per SFTK.exe build (BUILD_PLAN §3 SC1). A table keyed by Build::name, so
// System.cxx's positional Build table stays as it is; SC2 reads it, and RX2's corrections land here. VAs at the
// preferred base 0x400000 (Rebase them). No Windows or game includes: the unit tests read it as plain data.
namespace sfxt {

struct OnlineBuild {
	const char* name; // Build::name of the same SFTK.exe
	// The single-instance boot check (`$Windows/SingleInstance`): `cmp eax, ERROR_ALREADY_EXISTS` after
	// CreateMutexW, then the short jump that skips the "already running" exit (`eb` built in, `75` stock).
	uintptr_t multiInstanceCmp, multiInstanceJump;
	// The imm8 of the `push 1` (bytes 6A 01 at this - 1) that picks the save's user: 1 the signed-in XUID, 2 the
	// offline one (0x1000100010001000), which keeps one save whatever XUID xlive reports.
	uintptr_t saveXuidPush;
	// Input::Director's primary vftable; the director's data D is *(director + 0x54) (BATTLE_INPUT).
	uintptr_t inputDirectorVftable;
	// Fast boot (FB, FAST_BOOT.md §6): Advertise::Title vf38, the wait for Start once a user is signed in (thiscall
	// title, slot; ret 4); the jle of titleWait's attract countdown (fastboot::FreezeCountdown); the dialog manager's
	// open (thiscall, 12 stack args, ret 30h, the second a std::string* dialog id).
	uintptr_t titlePressWait, fastBootCountdown, dialogOpen;
	// The menu pads' input devices (FB, as built): the device list's getter (no arguments, returns the static
	// std::vector<Device*>), and the pad manager's assign (usercall eax manager, ecx menu pad, stack device; ret 4),
	// which PadPressed calls when an unassigned device presses. At the first title no pad has a device yet.
	uintptr_t padDevices, padAssign;

	// The replay recorder (REPLAY, Sidecar.cxx ForEachExtra): the global that holds the Battle::ReplayIO singleton
	// (shared_ptr {object, count}), ReplayIO's vftable, the vftable of the run-length codec each of its per-slot,
	// per-round streams writes through, and Battle::Replay::Director's primary vftable. 0 = not ported.
	uintptr_t replayIoGlobal, replayIoVftable, replayCodecVftable, replayDirectorVftable;
	// The notices (UNLOCK, NOTICES.md): the dialog manager's getter (cdecl, no arguments; the object dialogOpen is called
	// on: +0x0C the shown MessageBoxWindow, +0x14 its state, 0 idle; the window's +0x48 state, 3 idle and reading the
	// pads, and +0x64 its handle), and the main menu's "takes input" step (usercall, eax the main menu's event; it sets
	// the event's +0x48 to 2 once the main menu's notices are done, or at once when there are none). 0 = not ported.
	uintptr_t dialogManager, mainMenuReady;
};

// The row for a Build::name, or null for a build without one (then the sidecar patches nothing for online play).
const OnlineBuild* FindOnlineBuild(const char* buildName);

// `cmp eax, imm32` is 5 bytes: the jump follows it directly in both builds (RX2 disassembly).
constexpr uintptr_t kMultiInstanceCmpSize = 5;

} // namespace sfxt
