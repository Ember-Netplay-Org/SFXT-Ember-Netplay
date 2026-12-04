#pragma once

#include <cstdint>

#include "GuestSites.hxx"

// Addresses of the sidecar's boot patches, fast boot, notices, colours and guests, per SFTK.exe build (BUILD_PLAN §3
// SC1). A table keyed by Build::name, so Build.cxx's positional Build table stays as it is; RX2's
// corrections land here. VAs at the preferred base 0x400000 (Rebase them). No Windows or game includes: the unit tests
// read it as plain data.
namespace sfxt {

struct OnlineBuild {
	const char* name; // Build::name of the same SFTK.exe
	// The single-instance boot check (`$Windows/SingleInstance`): `cmp eax, ERROR_ALREADY_EXISTS` after
	// CreateMutexW, then the short jump that skips the "already running" exit (`eb` built in, `75` stock).
	uintptr_t multiInstanceCmp, multiInstanceJump;
	// The imm8 of the `push 1` (bytes 6A 01 at this - 1) that picks the save's user: 1 the signed-in XUID, 2 the
	// offline one (0x1000100010001000), which keeps one save whatever XUID xlive reports.
	uintptr_t saveXuidPush;
	// Fast boot (FB, FAST_BOOT.md §6): Advertise::Title vf38, the wait for Start once a user is signed in (thiscall
	// title, slot; ret 4); the jle of titleWait's attract countdown (fastboot::FreezeCountdown); the dialog manager's
	// open (thiscall, 12 stack args, ret 30h, the second a std::string* dialog id).
	uintptr_t titlePressWait, fastBootCountdown, dialogOpen;
	// The menu pads' input devices (FB, as built): the device list's getter (no arguments, returns the static
	// std::vector<Device*>), and the pad manager's assign (usercall eax manager, ecx menu pad, stack device; ret 4),
	// which PadPressed calls when an unassigned device presses. At the first title no pad has a device yet.
	uintptr_t padDevices, padAssign;
	// The notices (UNLOCK, NOTICES.md): the main menu's "takes input" step (usercall, eax the main menu's event; it sets
	// the event's +0x48 to 2 once the main menu's notices are done, or at once when there are none). 0 = not ported.
	uintptr_t mainMenuReady;
	// The spectator round-2 fix (TEST_PLAN §1.1, ADDRESSES.md `spect.fix`): in Input::Director's round reset, the
	// `jz short +5` (74 05) that XLLN's quick patch makes `jmp short +5` (EB 05), so a spectator's director restarts its
	// input frames at each round as the players' do. fc1d9604 has it in the file; the Complete PC Fix's unpacked
	// 13d70093 gets it in memory (Instance.cxx), so every Community game runs the bytes the e2e runs ran. 0 = left as
	// the build has it (Steam).
	uintptr_t spectatorRoundJump;
	// The console colour customs (COLOURS, Colours.hxx; ADDRESSES.md "COLOURS"): the Customize palette's builder (cdecl
	// count*, rgba float[64][4], kind int32[64], extra4 float[64][4], extra3 float[64][3]; its one caller, 0x801281 in the
	// boot step 0x801240, passes the globals), the DLC colour table (40 rows {item, colour id, offer, title} of 16 bytes)
	// and, in the DLC manager's table fill, the imm8 of that table's loop bound (40) and the four imm32s that address the
	// rows' fields (+0 item, +4 colour id, +8 offer, +0xC title). 0 = not ported (Steam): no console colours.
	uintptr_t colourPalette, colourTable, colourTableBound, colourItemRef, colourIdRef, colourOfferRef, colourTitleRef;
	// The PS3/Vita guest characters (GUESTS, Guests.hxx; GuestSites.hxx has the fields). Null = not ported (Steam):
	// the guests stay as the build has them.
	const guests::Sites* guests;
};

// The row for a Build::name, or null for a build without one (then the sidecar patches nothing for online play).
const OnlineBuild* FindOnlineBuild(const char* buildName);

// `cmp eax, imm32` is 5 bytes: the jump follows it directly in both builds (RX2 disassembly).
constexpr uintptr_t kMultiInstanceCmpSize = 5;

} // namespace sfxt
