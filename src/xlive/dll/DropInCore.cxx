#include "DropInCore.hxx"

#include <windows.h>

#include <cstring>
#include <cwctype>

namespace xlive::dropin {
namespace {

std::string Trim(const std::string& s) {
	size_t a = 0, b = s.size();
	while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
	while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
	return s.substr(a, b - a);
}

std::string Lower(std::string s) {
	for (char& c : s)
		if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
	return s;
}

// UTF-8 when the bytes are valid UTF-8, else the ANSI code page (a Notepad file from an older Windows).
std::wstring Widen(const std::string& s) {
	if (s.empty()) return {};
	UINT page = CP_UTF8;
	int n = MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), nullptr, 0);
	if (n <= 0) {
		page = CP_ACP;
		n = MultiByteToWideChar(page, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
	}
	std::wstring wide(static_cast<size_t>(n), L'\0');
	MultiByteToWideChar(page, 0, s.data(), static_cast<int>(s.size()), &wide[0], n);
	return wide;
}

std::vector<std::string> Lines(const std::string& text) {
	std::vector<std::string> out;
	size_t start = text.size() >= 3 && !std::memcmp(text.data(), "\xEF\xBB\xBF", 3) ? 3 : 0;
	while (start <= text.size()) {
		size_t end = text.find('\n', start);
		if (end == std::string::npos) end = text.size();
		out.push_back(text.substr(start, end - start));
		start = end + 1;
	}
	return out;
}

bool Separator(wchar_t c) { return c == L'\\' || c == L'/'; }

bool Absolute(const std::wstring& p) {
	return (p.size() >= 2 && p[1] == L':') || (p.size() >= 2 && Separator(p[0]) && Separator(p[1]));
}

const IMAGE_NT_HEADERS* Headers(const void* base) {
	const auto* dos = static_cast<const IMAGE_DOS_HEADER*>(base);
	if (!dos || dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
	const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(static_cast<const uint8_t*>(base) + dos->e_lfanew);
	return nt->Signature == IMAGE_NT_SIGNATURE ? nt : nullptr;
}

} // namespace

Config ParseIni(const std::string& text) {
	Config config;
	int number = 0;
	for (const std::string& raw : Lines(text)) {
		++number;
		const std::string line = Trim(raw);
		if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;
		const size_t eq = line.find('=');
		if (eq == std::string::npos) {
			config.notes.push_back("ember.ini line " + std::to_string(number) + ": no '=', skipped");
			continue;
		}
		const std::string key = Lower(Trim(line.substr(0, eq)));
		const std::string value = Trim(line.substr(eq + 1));
		auto flag = [&](bool& out) {
			if (value == "1" || Lower(value) == "true" || Lower(value) == "yes" || Lower(value) == "on") out = true;
			else if (value == "0" || Lower(value) == "false" || Lower(value) == "no" || Lower(value) == "off") out = false;
			else config.notes.push_back("ember.ini line " + std::to_string(number) + ": " + key + "=" + value + " is not 0 or 1, kept " + (out ? "1" : "0"));
		};
		if (key == "emberdir") {
			std::string dir = value;
			if (dir.size() >= 2 && dir.front() == '"' && dir.back() == '"') dir = dir.substr(1, dir.size() - 2);
			config.emberDir = Widen(dir);
		} else if (key == "portable") {
			flag(config.portable);
		} else if (key == "enabled") {
			flag(config.enabled);
		} else {
			config.notes.push_back("ember.ini line " + std::to_string(number) + ": unknown key " + key + ", skipped");
		}
	}
	return config;
}

std::wstring ResolveEmberDir(const std::wstring& iniDir, const std::wstring& value) {
	if (value.empty()) return {};
	std::wstring path = Absolute(value) ? value : iniDir + L"\\" + value;
	for (wchar_t& c : path)
		if (c == L'/') c = L'\\';
	// The root: "C:\" or "\\server\share\"; the rest is folded part by part.
	std::wstring root;
	size_t at = 0;
	if (path.size() >= 2 && path[1] == L':') {
		root = path.substr(0, 2);
		at = 2;
	} else if (path.size() >= 2 && path[0] == L'\\' && path[1] == L'\\') {
		size_t server = path.find(L'\\', 2);
		size_t share = server == std::wstring::npos ? std::wstring::npos : path.find(L'\\', server + 1);
		root = path.substr(0, share);
		at = share == std::wstring::npos ? path.size() : share;
	}
	std::vector<std::wstring> parts;
	while (at < path.size()) {
		while (at < path.size() && path[at] == L'\\') ++at;
		size_t end = path.find(L'\\', at);
		if (end == std::wstring::npos) end = path.size();
		const std::wstring part = path.substr(at, end - at);
		if (part == L"..") {
			if (!parts.empty()) parts.pop_back();
		} else if (!part.empty() && part != L".") {
			parts.push_back(part);
		}
		at = end;
	}
	std::wstring out = root;
	for (const std::wstring& part : parts) out += L"\\" + part;
	return out.empty() || out == root ? root + L"\\" : out;
}

std::vector<std::pair<std::wstring, std::wstring>> ParseEnvFile(const std::string& text) {
	std::vector<std::pair<std::wstring, std::wstring>> out;
	for (std::string line : Lines(text)) {
		while (!line.empty() && line.back() == '\r') line.pop_back();
		const size_t eq = line.find('=');
		if (eq == std::string::npos || eq == 0 || line[0] == '#') continue;
		out.emplace_back(Widen(line.substr(0, eq)), Widen(line.substr(eq + 1)));
	}
	return out;
}

std::vector<std::pair<std::wstring, std::wstring>> PlanEnvironment(const Config& config, const std::wstring& emberDir,
	const std::string& envFileText, const EnvLookup& lookup) {
	std::vector<std::pair<std::wstring, std::wstring>> plan = ParseEnvFile(envFileText);
	auto upper = [](std::wstring s) {
		for (wchar_t& c : s) c = static_cast<wchar_t>(std::towupper(c));
		return s;
	};
	// Set by now: in the plan (sfxt.env) or in the process (the user's environment, a shortcut's).
	auto isSet = [&](const std::wstring& name, std::wstring* value) {
		for (auto it = plan.rbegin(); it != plan.rend(); ++it) {
			if (upper(it->first) == upper(name)) {
				if (value) *value = it->second;
				return true;
			}
		}
		std::wstring found;
		if (!lookup(name, found)) return false;
		if (value) *value = found;
		return true;
	};
	auto byDefault = [&](const wchar_t* name, const std::wstring& value) {
		if (!isSet(name, nullptr)) plan.emplace_back(name, value);
	};
	if (config.portable) byDefault(L"SFXT_DATA_DIR", emberDir + L"\\" + kDataFolder);
	byDefault(L"SFXT_FAST_BOOT", L"1");
	byDefault(L"SFXT_DLC_DIR", emberDir + L"\\dlc"); // only read when XLiveLessNess\dlc lacks the packs (Content.cxx)
	byDefault(L"SteamAppId", kSteamAppId);
	byDefault(L"SteamGameId", kSteamAppId);
	// The sidecar's imports come from its own folder (LoadLibraryEx with the altered search path); the DLLs it and its
	// dependencies load later by name (crashpad's, sentry's) find them on PATH, as under the launcher.
	std::wstring path;
	isSet(L"PATH", &path);
	plan.emplace_back(L"PATH", path.empty() ? emberDir : emberDir + L";" + path);
	return plan;
}

std::vector<uint8_t> JumpBytes(uintptr_t at, uintptr_t to) {
	const int32_t rel = static_cast<int32_t>(to - (at + kJumpSize));
	std::vector<uint8_t> bytes(kJumpSize);
	bytes[0] = 0xE9;
	std::memcpy(&bytes[1], &rel, sizeof rel);
	return bytes;
}

bool ImageImports(const void* base, const char* name) {
	const IMAGE_NT_HEADERS* nt = Headers(base);
	if (!nt) return false;
	const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	if (!dir.VirtualAddress || !dir.Size) return false;
	const auto* image = static_cast<const uint8_t*>(base);
	for (auto* d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(image + dir.VirtualAddress); d->Name; ++d) {
		const char* imported = reinterpret_cast<const char*>(image + d->Name);
		const char* file = imported;
		for (const char* c = imported; *c; ++c)
			if (*c == '\\' || *c == '/') file = c + 1;
		if (!_stricmp(file, name)) return true;
	}
	return false;
}

uintptr_t ImageEntryPoint(const void* base) {
	const IMAGE_NT_HEADERS* nt = Headers(base);
	if (!nt || !nt->OptionalHeader.AddressOfEntryPoint) return 0;
	return reinterpret_cast<uintptr_t>(base) + nt->OptionalHeader.AddressOfEntryPoint;
}

namespace {

bool WriteCode(uint8_t* at, const uint8_t* bytes, size_t size) {
	DWORD protect;
	if (!VirtualProtect(at, size, PAGE_EXECUTE_READWRITE, &protect)) return false;
	std::memcpy(at, bytes, size);
	VirtualProtect(at, size, protect, &protect);
	FlushInstructionCache(GetCurrentProcess(), at, size);
	return true;
}

} // namespace

bool WriteJump(uint8_t* at, const void* to, CodePatch& patch) {
	if (!at || patch.active) return false;
	std::memcpy(patch.saved, at, kJumpSize);
	const std::vector<uint8_t> jump = JumpBytes(reinterpret_cast<uintptr_t>(at), reinterpret_cast<uintptr_t>(to));
	if (!WriteCode(at, jump.data(), jump.size())) return false;
	patch.at = at;
	patch.active = true;
	return true;
}

bool Restore(CodePatch& patch) {
	if (!patch.active) return true;
	if (!WriteCode(patch.at, patch.saved, kJumpSize)) return false;
	patch.active = false;
	return true;
}

std::string Narrow(const std::wstring& text) {
	if (text.empty()) return {};
	const int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
	std::string out(static_cast<size_t>(n), '\0');
	WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &out[0], n, nullptr, nullptr);
	return out;
}

} // namespace xlive::dropin
