// This game instance: data folder, the two boot patches (D5, the save user) and the boot room (I11).
#include "Instance.hxx"

#include <windows.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>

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

// Every missing folder of an absolute path, outermost first (SFXT_DATA_DIR may be a fresh e2e run folder).
void CreateDirectories(const std::wstring& path) {
	for (size_t i = 1; i < path.size(); ++i)
		if (path[i] == L'\\' || path[i] == L'/') CreateDirectoryW(path.substr(0, i).c_str(), nullptr);
	CreateDirectoryW(path.c_str(), nullptr);
}

bool IsSeparator(wchar_t c) { return c == L'\\' || c == L'/'; }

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

SaveXuid PatchSaveXuid(uint8_t* push, bool keepOnline) {
	if (push[0] != kPushImm8 || (push[1] != kSaveSignedInUser && push[1] != kSaveOfflineUser)) return SaveXuid::Unknown;
	if (push[1] == kSaveOfflineUser) return SaveXuid::Offline; // an exe someone patched already: it cannot go online
	if (keepOnline) return SaveXuid::Online;
	return WriteCodeByte(&push[1], kSaveOfflineUser) ? SaveXuid::Offline : SaveXuid::PatchFailed;
}

std::wstring ResolveDataDir(const wchar_t* dataDirEnv, const wchar_t* appData) {
	if (dataDirEnv && *dataDirEnv) {
		std::wstring dir = dataDirEnv;
		// "D:\run\" and "D:\run" are one folder; "D:\" keeps its slash (a drive root needs it).
		while (dir.size() > 1 && IsSeparator(dir.back()) && dir[dir.size() - 2] != L':') dir.pop_back();
		return dir;
	}
	if (appData && *appData) return std::wstring(appData) + L"\\sfxt";
	return {};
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

int ParseBenchRank(const char* text) {
	if (!text || !*text) return 0;
	char* end = nullptr;
	const long rank = strtol(text, &end, 10);
	return !*end && rank >= kBestRank && rank <= kWorstRank ? static_cast<int>(rank) : 0;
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
	static const std::wstring dir = [] {
		wchar_t env[MAX_PATH], appData[MAX_PATH];
		const DWORD envLength = GetEnvironmentVariableW(L"SFXT_DATA_DIR", env, MAX_PATH);
		const DWORD appDataLength = GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH);
		std::wstring resolved = ResolveDataDir(envLength && envLength < MAX_PATH ? env : nullptr,
		                                       appDataLength && appDataLength < MAX_PATH ? appData : nullptr);
		if (!resolved.empty()) CreateDirectories(resolved);
		return resolved;
	}();
	return dir;
}

std::wstring DataPath(const wchar_t* file) {
	const std::wstring& dir = DataDir();
	if (dir.empty()) return {};
	return IsSeparator(dir.back()) ? dir + file : dir + L"\\" + file;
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
		const char* text = getenv("SFXT_BRIDGE_PORT");
		const int parsed = ParsePortBase(text);
		if (parsed) return parsed;
		Log("sidecar: SFXT_BRIDGE_PORT %s is not a usable port base (1024..%d), using %d", text, 65536 - kPortsPerInstance,
		    kDefaultPortBase);
		return kDefaultPortBase;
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

void PreseedComputerRank(const OnlineBuild& build) {
	static bool done;
	if (done) return;
	done = true;
	const char* text = getenv("SFXT_BENCH_RANK");
	if (!text) return;
	const int rank = ParseBenchRank(text);
	if (!rank) {
		Log("online: SFXT_BENCH_RANK \"%s\" is not a rank %d..%d; left as it is", text, kBestRank, kWorstRank);
		return;
	}
	// The Online Battle item asks for a benchmark while this is 0. The next save stores it with the current settings
	// hash, so a later load keeps it (RX2 U4: SaveDataControllerImplWin32::vf6 copies it, C 0x7FD7E0).
	auto* global = reinterpret_cast<uint32_t*>(Rebase(build.computerRank));
	Log("online: computer rank %u -> %d (SFXT_BENCH_RANK)", *global, rank);
	*global = static_cast<uint32_t>(rank);
}

std::string BridgeArgs(bool host, const std::string& ticket) {
	return NativeBridgeArgs(host, ticket, PortBase(), {getenv("SFXT_BRIDGE_ARGS"), getenv("SFXT_IMPAIR"), getenv("SFXT_IMPAIR_SEED")});
}

} // namespace sfxt::instance
