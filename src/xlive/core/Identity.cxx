#include "Identity.hxx"

#include <windows.h>

#include <cerrno>
#include <cstdlib>
#include <iterator>

namespace xlive {
namespace {

constexpr uint64_t kFnvOffsetBasis = 0xCBF29CE484222325ull;
constexpr uint64_t kFnvPrime = 0x100000001B3ull;

// A whole-string unsigned parse in the given base; nothing for empty, junk or overflow.
std::optional<uint64_t> ParseUnsigned(std::string text, int base) {
	if (base == 16 && text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) text.erase(0, 2);
	if (text.empty()) return std::nullopt;
	errno = 0;
	char* end = nullptr;
	unsigned long long value = std::strtoull(text.c_str(), &end, base);
	if (errno == ERANGE || end != text.c_str() + text.size() || text[0] == '-' || text[0] == '+') return std::nullopt;
	return value;
}

std::optional<std::string> Env(const char* name) {
	char buffer[256];
	DWORD n = GetEnvironmentVariableA(name, buffer, sizeof buffer);
	if (n == 0 || n >= sizeof buffer) return std::nullopt;
	return std::string(buffer, n);
}

std::string AsciiOnly(const wchar_t* text) {
	std::string out;
	for (; *text; ++text) {
		if (*text < 0x80) out.push_back(static_cast<char>(*text));
	}
	return out;
}

std::string WindowsUser() {
	wchar_t buffer[257] = {};   // UNLEN + 1
	DWORD size = static_cast<DWORD>(std::size(buffer));
	if (!GetUserNameW(buffer, &size)) return {};
	return AsciiOnly(buffer);
}

std::string MachineGuid() {
	// A 32-bit process reads the 64-bit view: MachineGuid is not mirrored into WOW6432Node.
	char buffer[64] = {};
	DWORD size = sizeof buffer;
	LSTATUS status = RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography", "MachineGuid",
		RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, buffer, &size);
	if (status != ERROR_SUCCESS) return {};
	return buffer;
}

} // namespace

uint64_t Fnv1a64(const std::string& bytes) {
	uint64_t hash = kFnvOffsetBasis;
	for (unsigned char c : bytes) {
		hash ^= c;
		hash *= kFnvPrime;
	}
	return hash;
}

std::string CleanUserName(const std::string& name) {
	std::string out;
	for (char c : name) {
		if (c >= 0x20 && c <= 0x7E && out.size() < kMaxUserName) out.push_back(c);
	}
	return out.empty() ? kDefaultUserName : out;
}

Identity MakeIdentity(const IdentitySources& sources) {
	Identity id;
	id.name = CleanUserName(sources.name ? *sources.name : sources.windowsUser);
	id.offlineXuid = kOfflineXuid;
	std::optional<uint64_t> fixed = sources.xuidHex ? ParseUnsigned(*sources.xuidHex, 16) : std::nullopt;
	std::optional<uint64_t> instance = sources.instance ? ParseUnsigned(*sources.instance, 10) : std::nullopt;
	if (fixed && *fixed != 0) {
		id.xuid = *fixed;
	} else if (instance) {
		id.xuid = kXuidInstanceBase | (*instance & kXuidInstanceMask);
	} else {
		id.xuid = kXuidOnlinePrefix | (Fnv1a64(sources.machineGuid + id.name) & kXuidHashMask);
	}
	return id;
}

IdentitySources ReadIdentitySources() {
	IdentitySources sources;
	sources.xuidHex = Env("SFXT_XUID");
	sources.instance = Env("SFXT_INSTANCE");
	sources.name = Env("SFXT_NAME");
	sources.windowsUser = WindowsUser();
	sources.machineGuid = MachineGuid();
	return sources;
}

} // namespace xlive
