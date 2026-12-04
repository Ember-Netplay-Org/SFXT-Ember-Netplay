#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "DataDir.hxx"
#include "../game/PortAddresses.hxx"

// This game instance: where it keeps its files and the boot patches that let several instances run side by side
// (BUILD_PLAN §2 I10/I11, §1 D5). The rules are plain functions so the unit tests run them on byte arrays and strings;
// Apply and the accessors read the process's environment and image.
namespace sfxt::instance {

// The single-instance site: the 5-byte `cmp eax, 0B7h` then the short jump's opcode and displacement.
constexpr size_t kMultiInstanceCmpSize = 5;
constexpr size_t kMultiInstanceSiteSize = kMultiInstanceCmpSize + 2;
constexpr uint8_t kCmpEaxImm32 = 0x3D, kJmpShort = 0xEB, kJnzShort = 0x75;
constexpr uint32_t kErrorAlreadyExists = 0xB7;

enum class MultiInstance {
	BuiltIn,     // `jmp short`: the Community Fix already runs any number of instances
	Patched,     // was `jnz short` (retail 1.4 13d7, Steam): rewritten to `jmp short`
	Unknown,     // other bytes: not touched, and the e2e preflight fails on the log line
	PatchFailed, // stock bytes, but the page could not be made writable
};
// Reads the site (kMultiInstanceSiteSize bytes at PortAddresses instance.multiInstanceCmp) and rewrites the jump's opcode
// when it is the stock one. The displacement is the same in both builds (to the normal boot path), so only the
// opcode changes.
MultiInstance PatchMultiInstance(uint8_t* site);

// The spectator round-2 fix's site (PortAddresses instance.spectatorRoundJump): `jz short +5` stock, `jmp short +5` fixed.
constexpr uint8_t kJzShort = 0x74, kSpectatorRoundSkip = 0x05;
enum class SpectatorRound {
	BuiltIn,     // `jmp short +5`: fc1d9604, the XLLN quick patch on disk
	Patched,     // was `jz short +5` (13d70093 as the Complete PC Fix unpacks it): rewritten to `jmp short`
	Unknown,     // other bytes: not touched
	PatchFailed,
};
// Reads the two bytes at the site and rewrites the opcode when it is the stock one.
SpectatorRound PatchSpectatorRound(uint8_t* site);

// The save user's `push imm8`: 6A 01 stock (the signed-in XUID's save), 6A 02 offline.
constexpr uint8_t kPushImm8 = 0x6A, kSaveSignedInUser = 1, kSaveOfflineUser = 2;
enum class SaveXuid {
	Offline,     // patched to (or already) the offline user: one save whatever XUID xlive reports
	Online,      // SFXT_SAVE_XUID=online: left stock, a save per XUID (e2e instances, until RX3 shows one is safe)
	Unknown,     // other bytes: not touched
	PatchFailed,
};
// `push` points at the 6A (PortAddresses instance.saveXuidPush).
SaveXuid PatchSaveXuid(uint8_t* push, bool keepOnline);

// The game reads SYSTEM/RenderingThread once at boot (sub_57C560: `mov ecx, "$Afx/RenderingThread"; lea edx,[edi+0D0h];
// call <get flag>`, then `mov [edi+120h], eax`). ON runs a second render thread and shows the picture a frame late, which
// adds latency and stutter to a rollback game. Ember forces it off from its launcher and leaves the player's file alone;
// so does this: the call becomes `xor eax, eax; nop x3`, so the flag reads 0 and config.ini keeps its value.
constexpr size_t kRenderingThreadCallSize = 5;
// Offset of that call in [code, code+size) when the byte pattern occurs exactly once, else -1 (none or ambiguous).
// `*stringAddress` gets the address the `mov ecx` loads, for the caller to check it names the setting.
long FindRenderingThreadCall(const uint8_t* code, size_t size, uint32_t* stringAddress);
// Rewrites a found call; false if it is not the stock call (already patched, other bytes).
bool PatchRenderingThreadCall(uint8_t* call);

// SFXT_DATA_DIR when set (no trailing slash), else %APPDATA%\sfxt; empty when neither is known. The one I11 rule, which
// the launcher and xlive.dll use too (src/xlive/core/DataDir.hxx).
using xlive::ResolveDataDir;

// --- The running process (Instance.cxx, Win32) ---

// The data folder (resolved once, created with its parents): sfxt.log, press.txt, state dumps.
const std::wstring& DataDir();
std::wstring DataPath(const wchar_t* file);
std::string Utf8(const std::wstring& text);

// DllMain, once the build is known: the boot patches at the build's sites, with their I10 lines.
void Apply(const game::PortAddresses::Instance& sites);
// Boot patch, any build (found by bytes): the game's render thread off. SFXT_RENDER_THREAD=1 keeps config.ini's setting.
void DisableRenderingThread();

} // namespace sfxt::instance
