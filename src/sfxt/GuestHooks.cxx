// The guest characters in the running game (Guests.hxx): each feature's writes, its I10 line, and the state the
// room's fingerprint reads.
#include <windows.h>

#include <cstdlib>
#include <string>

#include "Guests.hxx"
#include "Sfxt.hxx"
#include "patch/Redirect.hxx"

namespace sfxt::guests {
namespace {

// The guests whose every feature this build of the sidecar makes: Toro, Kuro and Cole (selectable, no props yet).
constexpr uint8_t kSupported = 1 << kWHC | 1 << kBLC | 1 << kCMG;

struct Feature {
	const char* name;
	std::vector<Write> writes;
};
std::vector<Feature> g_features; // the ones that went in, for Restore
State g_state = State::Off;
uint8_t g_playable;

bool Exists(const char* relative) {
	static const std::wstring game = patch::GameFolder();
	if (game.empty()) return false;
	std::wstring path = game + L'\\';
	for (const char* c = relative; *c; ++c) path += static_cast<wchar_t>(*c);
	// Through the patch overlay's hooks (attached before this runs), so a file only the overlay holds counts.
	const DWORD attributes = GetFileAttributesW(path.c_str());
	return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

std::string Codes(uint8_t mask) {
	std::string codes;
	for (uint8_t g = 0; g < kGuestCount; ++g)
		if (mask >> g & 1) codes += (codes.empty() ? "" : " ") + std::string(kCodes[g]);
	return codes.empty() ? "none" : codes;
}

// One feature: in whole, or not at all, with its line. False when it met other bytes or could not write.
bool Install(const char* name, std::vector<Write> writes, uint8_t mask, uintptr_t base) {
	if (writes.empty()) {
		Log("sidecar: guests: %s off (the game's strings are not where the Community build has them)", name);
		return false;
	}
	size_t bad = 0;
	const Outcome outcome = WriteAll(writes, &bad);
	if (outcome != Outcome::On) {
		Log("sidecar: guests: %s off (0x%X %s)", name,
		    static_cast<unsigned>(reinterpret_cast<uintptr_t>(writes[bad].at) - base + 0x400000),
		    outcome == Outcome::Unknown ? "holds other bytes: nothing written" : "could not be made writable: put back");
		return false;
	}
	Log("sidecar: guests: %s on (%s, %zu sites)", name, Codes(mask).c_str(), writes.size());
	g_features.push_back({name, std::move(writes)});
	return true;
}

} // namespace

State CurrentState() {
	return g_state;
}

uint8_t Playable() {
	return g_playable;
}

void Apply(const OnlineBuild& build) {
	if (!build.guests) return Log("sidecar: guests: off (not ported to the %s build)", build.name);
	if (const char* env = getenv("SFXT_GUESTS"); env && !atoi(env))
		return Log("sidecar: guests: off (SFXT_GUESTS=0)");
	const Sites& sites = *build.guests;
	const uintptr_t base = Rebase(0x400000);
	const uint8_t present = PresentGuests(Exists);
	if (!present) return Log("sidecar: guests: off (no guest's data in the game folder or the patch)");
	const uint8_t mask = present & kSupported;
	if (!mask) return Log("sidecar: guests: off (data only for %s, which this Ember does not make playable)", Codes(present).c_str());
	bool ok = Install("codes", CodeWrites(sites, mask, base), mask, base);
	ok &= Install("select", SiteWrites(sites.select, sites.selectCount, mask, base), mask, base);
	g_state = ok ? State::On : State::Failed;
	g_playable = ok ? mask : 0;
}

void Restore() {
	for (size_t i = g_features.size(); i--;) UndoAll(g_features[i].writes);
	g_features.clear();
}

} // namespace sfxt::guests
