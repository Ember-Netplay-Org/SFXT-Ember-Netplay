#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "DataDir.hxx"
#include "OnlineBuild.hxx"

// This game instance: where it keeps its files, the boot patches that let several instances run side by side, and
// the room it opens at boot (BUILD_PLAN §2 I10/I11, §1 D5). The rules are plain functions so the unit tests run them
// on byte arrays and strings; Apply and the accessors read the process's environment and image.
namespace sfxt::instance {

// The single-instance site: the 5-byte `cmp eax, 0B7h` then the short jump's opcode and displacement.
constexpr size_t kMultiInstanceSiteSize = kMultiInstanceCmpSize + 2;
constexpr uint8_t kCmpEaxImm32 = 0x3D, kJmpShort = 0xEB, kJnzShort = 0x75;
constexpr uint32_t kErrorAlreadyExists = 0xB7;

enum class MultiInstance {
	BuiltIn,     // `jmp short`: the Community Fix already runs any number of instances
	Patched,     // was `jnz short` (retail 1.4 13d7, Steam): rewritten to `jmp short`
	Unknown,     // other bytes: not touched, and the e2e preflight fails on the log line
	PatchFailed, // stock bytes, but the page could not be made writable
};
// Reads the site (kMultiInstanceSiteSize bytes at OnlineBuild::multiInstanceCmp) and rewrites the jump's opcode
// when it is the stock one. The displacement is the same in both builds (to the normal boot path), so only the
// opcode changes.
MultiInstance PatchMultiInstance(uint8_t* site);

// The save user's `push imm8`: 6A 01 stock (the signed-in XUID's save), 6A 02 offline.
constexpr uint8_t kPushImm8 = 0x6A, kSaveSignedInUser = 1, kSaveOfflineUser = 2;
enum class SaveXuid {
	Offline,     // patched to (or already) the offline user: one save whatever XUID xlive reports
	Online,      // SFXT_SAVE_XUID=online: left stock, a save per XUID (e2e instances, until RX3 shows one is safe)
	Unknown,     // other bytes: not touched
	PatchFailed,
};
// `push` points at the 6A (OnlineBuild::saveXuidPush - 1).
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

// SFXT_ROOM: `host`, `join:<ticket|code>`, `hub` (the hub is external: spawn nothing), unset = no room at boot.
enum class RoomKind { None, Host, Join, Hub, Invalid };
struct RoomSpec {
	RoomKind kind = RoomKind::None;
	std::string ticket; // Join only
};
RoomSpec ParseRoomSpec(const char* text);

// B (SFXT_BRIDGE_PORT): the instance uses B..B+15 (I4: link, GGPO at B+9, seats at B+10..B+15).
constexpr int kDefaultPortBase = 17000, kPortsPerInstance = 16;
// The port base for the text, kDefaultPortBase when unset, 0 when it is not a usable port.
// This window (1024..65520) is the single I4/I11 rule for SFXT_BRIDGE_PORT; xlive applies the same one in
// src/xlive/core/Ports.hxx (UsablePortBase). D24 keeps xlive.dll free of sidecar imports, so change both together.
int ParsePortBase(const char* text);

// The native bridge's command line (I5): `host --base B` or `join "<ticket>" --base B`, then SFXT_BRIDGE_ARGS
// as given, then `--impair "<cfg>"` and `--seed <n>` from SFXT_IMPAIR / SFXT_IMPAIR_SEED. Null or empty parts are left
// out.
struct BridgeExtras {
	const char* args = nullptr;
	const char* impair = nullptr;
	const char* impairSeed = nullptr;
};
std::string NativeBridgeArgs(bool host, const std::string& ticket, int portBase, const BridgeExtras& extras);

// SFXT_BENCH_RANK: the computer rank to pre-seed (RX2 U4: 1 "A" .. 5 "E"), 0 for unset or anything else.
constexpr int kBestRank = 1, kWorstRank = 5;
int ParseBenchRank(const char* text);
// The rank PreseedComputerRank writes, 0 to leave it: SFXT_BENCH_RANK's when that is a rank; else kDefaultRank when the
// game's rank is 0 (never benchmarked, which makes LIVE Battle ask for the benchmark first: ID_DLG_WARNBENCH) and
// emberOnline (Ember's xlive with native online, NativeOnlineEnabled: the menus Ember takes the player through). A
// player on the game's own xlive (SFXT_XLIVE=game) or with SFXT_NATIVE_ONLINE=0 keeps 0, so the game asks as it
// always did. A player's own benchmark result (1..5) is kept. kDefaultRank is "A": a lobby filter lets rank n meet
// ranks up to 5 - n, so A is the rank every filter accepts (SAVES.md §1).
constexpr int kDefaultRank = kBestRank;
int RankToSeed(const char* benchRankEnv, uint32_t current, bool emberOnline);

// --- The running process (Instance.cxx, Win32) ---

// The data folder (resolved once, created with its parents): sfxt.log, press.txt, state dumps.
const std::wstring& DataDir();
std::wstring DataPath(const wchar_t* file);
std::string Utf8(const std::wstring& text);
std::wstring Wide(const std::string& utf8);

// DllMain, once the build is known: both boot patches, with their I10 lines.
void Apply(const OnlineBuild& build);
// Boot patch, any build (found by bytes): the game's render thread off. SFXT_RENDER_THREAD=1 keeps the player's setting.
void DisableRenderingThread();

// From the environment, read once: the port base (an unusable SFXT_BRIDGE_PORT is logged and gives the default) and
// the boot room.
int PortBase();
RoomSpec BootRoom();
// Once the save has loaded (the main menu is up): RankToSeed into the build's computer rank global, once. The game's
// next save stores it with the current screen-settings hash (SAVES.md, the safe pre-seed); save.dat is never written.
void PreseedComputerRank(const OnlineBuild& build, bool emberOnline);
// NativeBridgeArgs with this instance's port base and environment.
std::string BridgeArgs(bool host, const std::string& ticket);

} // namespace sfxt::instance
