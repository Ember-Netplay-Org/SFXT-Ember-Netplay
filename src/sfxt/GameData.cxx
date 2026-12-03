// The game data fingerprint (GameData.hxx).
#include "GameData.hxx"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <string>

#include "Guests.hxx"
#include "SidecarSound.hxx"
#include "Sfxt.hxx"
#include "net/VoiceLanguage.hxx"
#include "patch/Patch.hxx"
#include "patch/Redirect.hxx"

namespace sfxt {
namespace {

// FNV-1a over a file: enough to tell two copies of the game data apart.
// ponytail: not a cryptographic hash; it only has to catch honest mismatches.
unsigned long long HashFile(const char* path) {
	FILE* f = nullptr;
	if (fopen_s(&f, path, "rb") || !f) return 0;
	unsigned long long h = 1469598103934665603ull;
	unsigned char buffer[4096];
	for (size_t n; (n = fread(buffer, 1, sizeof buffer, f)) > 0;)
		for (size_t i = 0; i < n; ++i) h = (h ^ buffer[i]) * 1099511628211ull;
	fclose(f);
	return h;
}

// The gameplay data two copies must share, as the game reads it (the Ember SFxT Patch overlay applied):
// "patch=<id>-<version>;gameplay=<hash>;content=<hash>" from patch\manifest.json beside the sidecar
// (docs/design/patch/EMBER_PATCH.md). Without a manifest, the three lua tables as before:
// "const.lua=<hash>;const00.lua=<hash>;arcade_const.lua=<hash>". The game build is not part of it: every
// listed build runs the same 2013 gameplay code (docs/design/patch/VERSIONS.md). Then ";voice=jpn" or ";voice=other":
// the voice language is part of the sim (net/VoiceLanguage.hxx), so copies with different voices cannot play together. Last
// ";sim=voices" or ";sim=stock": whether this build runs the voices in the sim (VoicesInSim: Community, not yet Steam),
// so the two builds, whose sims differ, count as different game data; ";sim=unpatched" for a Community
// game whose voice human test did not patch (VoicePatchFailed), whose sim is neither.
std::string VoicePart(const std::wstring& game) {
	char cfg[4] = {};
	bool haveCfg = false;
	if (FILE* f = _wfopen((game + L"\\language.cfg").c_str(), L"rb")) {
		haveCfg = fread(cfg, 1, 3, f) == 3;
		fclose(f);
	}
	char registry[256] = {};
	bool haveRegistry = false;
	HKEY key = nullptr;
	if (!RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\CAPCOM\\Street Fighter X Tekken", 0, KEY_QUERY_VALUE, &key)) {
		DWORD type = 0, size = sizeof registry - 1;
		haveRegistry = !RegQueryValueExA(key, "Language", nullptr, &type, reinterpret_cast<BYTE*>(registry), &size);
		RegCloseKey(key);
	}
	return net::JapaneseVoices(haveCfg ? cfg : nullptr, haveRegistry ? registry : nullptr) ? ";voice=jpn" : ";voice=other";
}

// The folder this module was loaded from, with its trailing backslash: patch\manifest.json sits there.
std::wstring SidecarFolder() {
	HMODULE self = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
	                   reinterpret_cast<LPCWSTR>(&SidecarFolder), &self);
	wchar_t folder[MAX_PATH];
	GetModuleFileNameW(self, folder, MAX_PATH);
	if (wchar_t* slash = wcsrchr(folder, L'\\')) slash[1] = 0;
	return folder;
}

std::string Fingerprint(const std::wstring& manifest, const std::wstring& game) {
	std::string out = patch::DataFingerprint(manifest, game);
	// The guests' patches (Guests.hxx State): a copy whose guests differ would load other characters' data.
	const std::string sim = std::string(VoicesInSim() ? ";sim=voices" : VoicePatchFailed() ? ";sim=unpatched" : ";sim=stock") +
	                        ";guests=" + guests::Name(guests::CurrentState());
	if (!out.empty()) return out + VoicePart(game) + sim;
	for (const char* file : {"const.lua", "const00.lua", "arcade_const.lua"}) { // fopen is hooked too: the overlay's when served
		char part[64];
		const std::string path = patch::Narrow(game + L"\\patch\\CMN\\boot\\game\\" + patch::Widen(file));
		sprintf_s(part, "%s%s=%016llx", out.empty() ? "" : ";", file, HashFile(path.c_str()));
		out += part;
	}
	return out + VoicePart(game) + sim;
}

// Written once by LogGameData, before s_read is set.
std::string s_fingerprint;
std::atomic<bool> s_read{false};

} // namespace

void LogGameData() {
	const DWORD start = GetTickCount();
	const std::wstring manifest = SidecarFolder() + L"patch\\manifest.json", game = patch::GameFolder();
	const std::string fingerprint = Fingerprint(manifest, game);
	// The build line names the exe's code ("Community Fix v1.1" for every release of it); this one names the release.
	const patch::DataNames names = patch::GameDataNames(manifest, game);
	if (!names.target.empty()) Log("sidecar: game data: %s", names.update.empty() ? names.target.c_str() : names.update.c_str());
	Log("game data: fingerprint %s (%lu ms)", fingerprint.c_str(), GetTickCount() - start);
	s_fingerprint = fingerprint;
	s_read.store(true, std::memory_order_release);
}

const std::string* ReadDataFingerprint() {
	return s_read.load(std::memory_order_acquire) ? &s_fingerprint : nullptr;
}

} // namespace sfxt
