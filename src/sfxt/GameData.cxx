// The game data fingerprint (GameData.hxx).
#include "GameData.hxx"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <string>

#include "Guests.hxx"
#include "Sfxt.hxx"
#include "game/ModulePlace.hxx"
#include "net/GameLanguage.hxx"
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
// ";guests=<state>": a copy whose guests differ would load other characters' data. (The voices in the sim are the rollback
// core's, game/battle/BattleSound, the same in every copy of this build: the build id names the exe build.)
std::string VoicePart(const std::wstring& game) {
	const net::LanguageSources sources = net::ReadLanguageSources(game);
	return net::JapaneseVoices(sources.Cfg(), sources.Registry()) ? ";voice=jpn" : ";voice=other";
}

// The data itself: the patch's data fingerprint, or without a manifest the three lua tables' hashes.
std::string DataPart(const std::wstring& manifest, const std::wstring& game) {
	std::string out = patch::DataFingerprint(manifest, game);
	if (!out.empty()) return out;
	for (const char* file : {"const.lua", "const00.lua", "arcade_const.lua"}) { // fopen is hooked too: the overlay's when served
		char part[64];
		const std::string path = patch::Narrow(game + L"\\patch\\CMN\\boot\\game\\" + patch::Widen(file));
		sprintf_s(part, "%s%s=%016llx", out.empty() ? "" : ";", file, HashFile(path.c_str()));
		out += part;
	}
	return out;
}

// Written once by LogGameData, before s_read is set.
std::string s_fingerprint, s_drawn;
std::atomic<bool> s_read{false};

} // namespace

void LogGameData() {
	const DWORD start = GetTickCount();
	// patch\manifest.json is beside the sidecar.
	const std::wstring manifest = game::SidecarFolder() + L"\\patch\\manifest.json", game = game::GameFolder();
	const std::string data = DataPart(manifest, game);
	const std::string fingerprint = data + VoicePart(game) + ";guests=" + guests::Name(guests::CurrentState());
	// The build line names the exe's code ("Community Fix v1.1" for every release of it); this one names the release.
	const patch::DataNames names = patch::GameDataNames(manifest, game);
	if (!names.target.empty()) Log("sidecar: game data: %s", names.update.empty() ? names.target.c_str() : names.update.c_str());
	Log("game data: fingerprint %s (%lu ms)", fingerprint.c_str(), GetTickCount() - start);
	s_fingerprint = fingerprint;
	s_drawn = data;
	s_read.store(true, std::memory_order_release);
}

const std::string* ReadDataFingerprint() {
	return s_read.load(std::memory_order_acquire) ? &s_fingerprint : nullptr;
}

const std::string* ReadDrawnDataFingerprint() {
	return s_read.load(std::memory_order_acquire) ? &s_drawn : nullptr;
}

} // namespace sfxt
