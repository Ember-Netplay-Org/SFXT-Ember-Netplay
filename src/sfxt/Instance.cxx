// This game instance: data folder, the two boot patches (D5, the save user) and the boot room (I11).
#include "Instance.hxx"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <functional>

#include "Sfxt.hxx"

namespace sfxt::instance {
namespace {

// Code pages are read-execute: open the one byte, write it, put the protection back. The CPU must not run a stale
// copy, though nothing has run this code yet at DllMain (the exe's entry point comes after every DLL's DllMain).
bool WriteCodeByte(uint8_t* at, uint8_t value) {
	DWORD protect;
	if (!VirtualProtect(at, 1, PAGE_EXECUTE_READWRITE, &protect)) return false;
	*at = value;
	VirtualProtect(at, 1, protect, &protect);
	FlushInstructionCache(GetCurrentProcess(), at, 1);
	return true;
}


} // namespace

MultiInstance PatchMultiInstance(uint8_t* site) {
	uint32_t imm;
	memcpy(&imm, site + 1, sizeof imm);
	if (site[0] != kCmpEaxImm32 || imm != kErrorAlreadyExists) return MultiInstance::Unknown;
	uint8_t& jump = site[kMultiInstanceCmpSize];
	if (jump == kJmpShort) return MultiInstance::BuiltIn;
	if (jump != kJnzShort) return MultiInstance::Unknown;
	return WriteCodeByte(&jump, kJmpShort) ? MultiInstance::Patched : MultiInstance::PatchFailed;
}

SpectatorRound PatchSpectatorRound(uint8_t* site) {
	if (site[1] != kSpectatorRoundSkip) return SpectatorRound::Unknown;
	if (site[0] == kJmpShort) return SpectatorRound::BuiltIn;
	if (site[0] != kJzShort) return SpectatorRound::Unknown;
	return WriteCodeByte(site, kJmpShort) ? SpectatorRound::Patched : SpectatorRound::PatchFailed;
}

SaveXuid PatchSaveXuid(uint8_t* push, bool keepOnline) {
	if (push[0] != kPushImm8 || (push[1] != kSaveSignedInUser && push[1] != kSaveOfflineUser)) return SaveXuid::Unknown;
	if (push[1] == kSaveOfflineUser) return SaveXuid::Offline; // an exe someone patched already: it cannot go online
	if (keepOnline) return SaveXuid::Online;
	return WriteCodeByte(&push[1], kSaveOfflineUser) ? SaveXuid::Offline : SaveXuid::PatchFailed;
}


namespace {
// B9 <str> / 8D 97 D0 00 00 00 / E8 <rel32> / B9 <flag> / 8D 97 D0 00 00 00 / 89 87 20 01 00 00 ; -1 = any byte.
constexpr short kRenderingThreadPattern[] = {0xB9, -1, -1, -1, -1, 0x8D, 0x97, 0xD0, 0, 0, 0, 0xE8, -1, -1, -1, -1,
                                             0xB9, -1, -1, -1, -1, 0x8D, 0x97, 0xD0, 0, 0, 0, 0x89, 0x87, 0x20, 0x01, 0, 0};
constexpr size_t kPatternSize = sizeof kRenderingThreadPattern / sizeof *kRenderingThreadPattern;
constexpr size_t kCallAt = 11;
} // namespace

long FindRenderingThreadCall(const uint8_t* code, size_t size, uint32_t* stringAddress) {
	long found = -1;
	int matches = 0;
	for (size_t o = 0; o + kPatternSize <= size; ++o) {
		size_t k = 0;
		while (k < kPatternSize && (kRenderingThreadPattern[k] < 0 || code[o + k] == kRenderingThreadPattern[k])) ++k;
		if (k != kPatternSize || matches++) continue;
		found = static_cast<long>(o + kCallAt);
		if (stringAddress) memcpy(stringAddress, code + o + 1, sizeof *stringAddress);
	}
	return matches == 1 ? found : -1;
}

bool PatchRenderingThreadCall(uint8_t* call) {
	if (call[0] != 0xE8) return false;
	static const uint8_t kXorEax[kRenderingThreadCallSize] = {0x31, 0xC0, 0x90, 0x90, 0x90};
	DWORD protect;
	if (!VirtualProtect(call, sizeof kXorEax, PAGE_EXECUTE_READWRITE, &protect)) return false;
	memcpy(call, kXorEax, sizeof kXorEax);
	VirtualProtect(call, sizeof kXorEax, protect, &protect);
	FlushInstructionCache(GetCurrentProcess(), call, sizeof kXorEax);
	return true;
}

void DisableRenderingThread(bool fasterDisplay) {
	if (const char* keep = getenv("SFXT_RENDER_THREAD"); keep && *keep == '1') return Log("sidecar: render thread left as the game's setting (SFXT_RENDER_THREAD=1)");
	if (!fasterDisplay) return Log("sidecar: render thread left as the game's setting (Faster display off in Settings)");
	const auto* image = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
	const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(image + reinterpret_cast<const IMAGE_DOS_HEADER*>(image)->e_lfanew);
	const auto* section = IMAGE_FIRST_SECTION(nt);
	for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
		if (!(section[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
		uint32_t text = 0;
		const long at = FindRenderingThreadCall(image + section[i].VirtualAddress, section[i].Misc.VirtualSize, &text);
		if (at < 0) continue;
		const char* name = reinterpret_cast<const char*>(text);
		if (IsBadReadPtr(name, 21) || strcmp(name, "$Afx/RenderingThread")) return Log("sidecar: render thread: pattern found but the setting name differs, left alone");
		Log(PatchRenderingThreadCall(const_cast<uint8_t*>(image + section[i].VirtualAddress + at)) ? "sidecar: render thread: forced off (Faster display on; config.ini's value kept)"
		                                                                                        : "sidecar: render thread: patch failed");
		return;
	}
	Log("sidecar: render thread: call site not found (or ambiguous), left as the game has it");
}

RoomSpec ParseRoomSpec(const char* text) {
	if (!text || !*text) return {};
	if (!strcmp(text, "host")) return {RoomKind::Host, {}};
	if (!strcmp(text, "hub")) return {RoomKind::Hub, {}};
	constexpr char kJoin[] = "join:";
	if (!strncmp(text, kJoin, sizeof kJoin - 1)) {
		const char* ticket = text + sizeof kJoin - 1;
		// The ticket goes into the bridge's command line in quotes: one with a quote or a space is no ticket.
		if (*ticket && !strpbrk(ticket, "\" \t\r\n")) return {RoomKind::Join, ticket};
	}
	return {RoomKind::Invalid, {}};
}

int ParsePortBase(const char* text) {
	if (!text || !*text) return kDefaultPortBase;
	char* end = nullptr;
	errno = 0;
	const long base = strtol(text, &end, 10);
	if (errno || *end || base < 1024 || base + kPortsPerInstance - 1 > 65535) return 0;
	return static_cast<int>(base);
}

bool BindableBase(int base) {
	// The same pair the bridge's link server binds (rust/sfxt-bridge LinkServer::bind): a TCP listen and a UDP bind on
	// 127.0.0.1:base, no SO_REUSEADDR (the bridge sets none, so the probe sees the same AddrInUse it would). Winsock must
	// be up already (the caller's Winsock(), off the loader lock); we do not WSAStartup here.
	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	addr.sin_port = htons(static_cast<uint16_t>(base));
	bool ok = false;
	const SOCKET tcp = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (tcp != INVALID_SOCKET) {
		if (bind(tcp, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0 && listen(tcp, 1) == 0) {
			const SOCKET udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
			if (udp != INVALID_SOCKET) {
				ok = bind(udp, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0;
				closesocket(udp);
			}
		}
		closesocket(tcp);
	}
	return ok;
}

bool BindableUdpPort(int port) {
	// One UDP bind on 127.0.0.1:port, no SO_REUSEADDR (as the bridge's bind_udp). The GGPO/seat ports have no TCP leg, so
	// unlike BindableBase this never opens a listener: a benign TCP user on the sentinel must not reject the base.
	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	addr.sin_port = htons(static_cast<uint16_t>(port));
	const SOCKET udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (udp == INVALID_SOCKET) return false;
	const bool ok = bind(udp, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0;
	closesocket(udp);
	return ok;
}

bool BindableInstance(int base) {
	// The whole footprint an instance needs, not just the link: a base whose B binds but whose B+9/B+10 fall in an
	// OS-reserved range would pass the link test yet fail the bridge's GGPO/seat binds later (F-probe-2). B+9 and B+10
	// are UDP-only, so they go through BindableUdpPort.
	return BindableBase(base) && BindableUdpPort(base + kGgpoLocalOffset) && BindableUdpPort(base + kGgpoRemoteOffset);
}

bool BridgePortWasSet() {
	const char* text = getenv("SFXT_BRIDGE_PORT");
	// Set but garbage (ParsePortBase 0) is treated as unset/default, so it is still probed.
	return text && *text && ParsePortBase(text) != 0;
}

int ResolveConfiguredBase(bool* explicitSet) {
	// The one place the SFXT_BRIDGE_PORT rule lives: unset or garbage -> the default, a usable value -> itself, and
	// whether it was explicitly set (so it pins B unprobed). PortBase() and the sidecar's probe both derive from this.
	const char* text = getenv("SFXT_BRIDGE_PORT");
	if (explicitSet) *explicitSet = text && *text && ParsePortBase(text) != 0;
	const int parsed = ParsePortBase(text);
	return parsed ? parsed : kDefaultPortBase;
}

int ProbeUsablePortBase(int configured, bool explicitSet, const std::function<bool(int)>& bindable) {
	if (explicitSet) return configured; // an explicit SFXT_BRIDGE_PORT pins B (I4)
	for (int base = configured; base >= 1024 && base + kPortsPerInstance - 1 <= 65535; base += kPortBaseProbeStep)
		if (bindable(base)) return base;
	return configured; // nothing in the window binds: leave the default for the Create-time retry / bridge report
}

int ParseBenchRank(const char* text) {
	if (!text || !*text) return 0;
	char* end = nullptr;
	const long rank = strtol(text, &end, 10);
	return !*end && rank >= kBestRank && rank <= kWorstRank ? static_cast<int>(rank) : 0;
}

int RankToSeed(const char* benchRankEnv, uint32_t current, bool emberOnline) {
	if (const int rank = ParseBenchRank(benchRankEnv)) return rank;
	return emberOnline && current == 0 ? kDefaultRank : 0;
}

std::string NativeBridgeArgs(bool host, const std::string& ticket, int portBase, const BridgeExtras& extras) {
	std::string args = host ? "host" : "join \"" + ticket + "\"";
	args += " --base " + std::to_string(portBase);
	if (extras.args && *extras.args) args += std::string(" ") + extras.args;
	if (extras.impair && *extras.impair) args += std::string(" --impair \"") + extras.impair + "\""; // ';' and ',' inside
	if (extras.impairSeed && *extras.impairSeed) args += std::string(" --seed ") + extras.impairSeed;
	return args;
}

const std::wstring& DataDir() {
	static const std::wstring dir = xlive::DataDirFromEnvironment();
	return dir;
}

std::wstring DataPath(const wchar_t* file) {
	const std::wstring& dir = DataDir();
	if (dir.empty()) return {};
	return xlive::DataFile(dir, file);
}

std::string Utf8(const std::wstring& text) {
	if (text.empty()) return {};
	const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
	std::string out(size, '\0');
	WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
	return out;
}

std::wstring Wide(const std::string& utf8) {
	if (utf8.empty()) return {};
	const int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
	std::wstring out(size, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), size);
	return out;
}

void Apply(const OnlineBuild& build) {
	// I10's exact lines: the e2e preflight looks for "built in" (D5). Steam's stock jump is patched the same way as
	// retail 1.4's, so it logs the same line.
	switch (PatchMultiInstance(reinterpret_cast<uint8_t*>(Rebase(build.multiInstanceCmp)))) {
	case MultiInstance::BuiltIn: Log("sidecar: multi-instance: built in"); break;
	case MultiInstance::Patched: Log("sidecar: multi-instance: patched (13d7)"); break;
	case MultiInstance::Unknown: Log("sidecar: multi-instance: unknown bytes, not patched"); break;
	case MultiInstance::PatchFailed: Log("sidecar: multi-instance: patch failed (error %lu)", GetLastError()); break;
	}
	if (build.spectatorRoundJump) {
		switch (PatchSpectatorRound(reinterpret_cast<uint8_t*>(Rebase(build.spectatorRoundJump)))) {
		case SpectatorRound::BuiltIn: Log("sidecar: spectator round fix: built in"); break;
		case SpectatorRound::Patched: Log("sidecar: spectator round fix: patched (13d7)"); break;
		case SpectatorRound::Unknown: Log("sidecar: spectator round fix: unknown bytes, not patched"); break;
		case SpectatorRound::PatchFailed: Log("sidecar: spectator round fix: patch failed (error %lu)", GetLastError()); break;
		}
	}
	const char* saveXuid = getenv("SFXT_SAVE_XUID");
	const bool keepOnline = saveXuid && !strcmp(saveXuid, "online");
	switch (PatchSaveXuid(reinterpret_cast<uint8_t*>(Rebase(build.saveXuidPush - 1)), keepOnline)) {
	case SaveXuid::Offline: Log("sidecar: save xuid: offline (patched)"); break;
	case SaveXuid::Online: Log("sidecar: save xuid: online (SFXT_SAVE_XUID)"); break;
	case SaveXuid::Unknown: Log("sidecar: save xuid: unknown bytes"); break;
	case SaveXuid::PatchFailed: Log("sidecar: save xuid: patch failed (error %lu)", GetLastError()); break;
	}
}

int PortBase() {
	static const int base = [] {
		bool explicitSet = false;
		const int resolved = ResolveConfiguredBase(&explicitSet);
		// Resolved is the default when the value was unset, empty or garbage; only a set non-empty garbage value is worth
		// a line (ParsePortBase 0), as the pre-fold code logged. Unset and empty are the silent default.
		const char* text = getenv("SFXT_BRIDGE_PORT");
		if (!explicitSet && text && *text && ParsePortBase(text) == 0)
			Log("sidecar: SFXT_BRIDGE_PORT %s is not a usable port base (1024..%d), using %d", text,
			    65536 - kPortsPerInstance, kDefaultPortBase);
		return resolved;
	}();
	return base;
}

RoomSpec BootRoom() {
	static const RoomSpec room = [] {
		const char* text = getenv("SFXT_ROOM");
		RoomSpec spec = ParseRoomSpec(text);
		if (spec.kind == RoomKind::Invalid) Log("online: SFXT_ROOM \"%s\" is not host, join:<ticket|code> or hub; no room at boot", text);
		return spec;
	}();
	return room;
}

void PreseedComputerRank(const OnlineBuild& build, bool emberOnline) {
	static bool done;
	if (done) return;
	done = true;
	const char* text = getenv("SFXT_BENCH_RANK");
	if (text && !ParseBenchRank(text))
		Log("online: SFXT_BENCH_RANK \"%s\" is not a rank %d..%d; ignored", text, kBestRank, kWorstRank);
	// LIVE Battle asks for a benchmark while this is 0 (C 0xB32A20 ID_DLG_WARNBENCH; C 0xAD2010 and 0xA859D0
	// ID_DLG_WARNBENCH2). The next save stores it with the current settings hash, so a later load keeps it (RX2 U4:
	// SaveDataControllerImplWin32::vf6 copies it, C 0x7FD7E0). A display change zeroes it again at a load (the hash
	// rule), and the next boot sets it again.
	auto* global = reinterpret_cast<uint32_t*>(Rebase(build.computerRank));
	const int rank = RankToSeed(text, *global, emberOnline);
	if (!rank) return; // the player's own benchmark result stays
	Log("online: computer rank %u -> %d (%s)", *global, rank, ParseBenchRank(text) ? "SFXT_BENCH_RANK" : "not benchmarked");
	*global = static_cast<uint32_t>(rank);
}

std::string BridgeArgs(bool host, const std::string& ticket) {
	return NativeBridgeArgs(host, ticket, PortBase(), {getenv("SFXT_BRIDGE_ARGS"), getenv("SFXT_IMPAIR"), getenv("SFXT_IMPAIR_SEED")});
}

} // namespace sfxt::instance
