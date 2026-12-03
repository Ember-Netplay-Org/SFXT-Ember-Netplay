// This game instance: data folder and the boot patches (D5, the save user, the render thread).
#include "Instance.hxx"

#include <windows.h>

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

void DisableRenderingThread() {
	if (const char* keep = getenv("SFXT_RENDER_THREAD"); keep && *keep == '1') return Log("sidecar: render thread left as the game's setting (SFXT_RENDER_THREAD=1)");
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
		Log(PatchRenderingThreadCall(const_cast<uint8_t*>(image + section[i].VirtualAddress + at)) ? "sidecar: render thread: forced off (config.ini's value kept)"
		                                                                                        : "sidecar: render thread: patch failed");
		return;
	}
	Log("sidecar: render thread: call site not found (or ambiguous), left as the game has it");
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

} // namespace sfxt::instance
