#pragma once

#include <cstdint>

// Addresses the native online flow needs, per SFTK.exe build (BUILD_PLAN §3 SC1). A table keyed by Build::name, so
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
	// Input::Director's primary vftable; the director's data D is *(director + 0x54) (BATTLE_INPUT, I9).
	uintptr_t inputDirectorVftable;
	// Input::Director round reset (stdcall D, key; ret 8), message handler (stdcall D, msg; ret 8) and the
	// spectator/replay stream writer (D2).
	uintptr_t inputRoundReset, inputMessage, inputStreamWrite;
	// The computer rank global (u32: 0 not benchmarked, 1 "A" .. 5 "E"), read by the Online Battle item.
	uintptr_t computerRank;
};

// The row for a Build::name, or null for a build without one (then the sidecar patches nothing for online play).
const OnlineBuild* FindOnlineBuild(const char* buildName);

// `cmp eax, imm32` is 5 bytes: the jump follows it directly in both builds (RX2 disassembly).
constexpr uintptr_t kMultiInstanceCmpSize = 5;

} // namespace sfxt
