// The guest characters' rules (Guests.hxx): the writes of each feature, checked and made all or nothing. No game
// state: the unit tests run these on pages of their own.
#include "Guests.hxx"

#include <windows.h>

#include <cstdio>
#include <cstring>

namespace sfxt::guests {
namespace {

constexpr uintptr_t kImageBase = 0x400000;

bool Put(uint8_t* at, const uint8_t* bytes, size_t size) {
	DWORD protect;
	if (!VirtualProtect(at, size, PAGE_EXECUTE_READWRITE, &protect)) return false;
	memcpy(at, bytes, size);
	VirtualProtect(at, size, protect, &protect);
	FlushInstructionCache(GetCurrentProcess(), at, size);
	return true;
}

bool Wanted(uint8_t guest, uint8_t mask) {
	return guest == kAnyGuest ? mask != 0 : guest < kGuestCount && (mask >> guest & 1);
}

} // namespace

Outcome WriteAll(const std::vector<Write>& writes, size_t* bad) {
	for (size_t i = 0; i < writes.size(); ++i)
		if (memcmp(writes[i].at, writes[i].from, writes[i].size)) {
			if (bad) *bad = i;
			return Outcome::Unknown;
		}
	for (size_t i = 0; i < writes.size(); ++i)
		if (!Put(writes[i].at, writes[i].to, writes[i].size)) {
			if (bad) *bad = i;
			while (i--) Put(writes[i].at, writes[i].from, writes[i].size);
			return Outcome::Failed;
		}
	return Outcome::On;
}

void UndoAll(const std::vector<Write>& writes) {
	for (size_t i = writes.size(); i--;)
		if (!memcmp(writes[i].at, writes[i].to, writes[i].size)) Put(writes[i].at, writes[i].from, writes[i].size);
}

Write ByteWrite(const Site& site, uintptr_t base) {
	Write w{reinterpret_cast<uint8_t*>(base + (site.va - kImageBase)), site.size, {}, {}};
	memcpy(w.from, site.orig, site.size);
	memcpy(w.to, site.patched, site.size);
	return w;
}

Write PointerWrite(uintptr_t at, uint32_t from, uint32_t to) {
	Write w{reinterpret_cast<uint8_t*>(at), 4, {}, {}};
	memcpy(w.from, &from, 4);
	memcpy(w.to, &to, 4);
	return w;
}

Write HookWrite(const Site& site, uintptr_t base, const void* target, bool call) {
	Write w{reinterpret_cast<uint8_t*>(base + (site.va - kImageBase)), site.size, {}, {}};
	memcpy(w.from, site.orig, site.size);
	memset(w.to, 0x90, site.size);
	w.to[0] = call ? 0xE8 : 0xE9;
	const int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(target) - (reinterpret_cast<uintptr_t>(w.at) + 5));
	memcpy(w.to + 1, &rel, 4);
	return w;
}

namespace {

// Each guest's borrowed class (the module's own pairs: Mega Man's gun is Yoshimitsu's component's, Pac-Man has no prop
// of his own and gets Cody's plain one).
constexpr struct {
	Guest guest;
	char as[4];
	PropFlags flags;
} kProps[] = {
	{kCMG, "CDY", {false, true}},
	{kMGM, "YOS", {false, false}},
	{kWHC, "CDY", {true, false}},
	{kBLC, "CDY", {true, false}},
	{kPCM, "CDY", {false, false}},
};

} // namespace

const float kUnflipped[4] = {1.0f, 1.0f, 1.0f, 1.0f};

PropFlags RemapCode(uint8_t* code, uint8_t mask) {
	uint32_t size, capacity;
	memcpy(&size, code + 16, 4);
	memcpy(&capacity, code + 20, 4);
	if (size != 3 || capacity >= 16) return {};
	for (const auto& p : kProps)
		if ((mask >> p.guest & 1) && !memcmp(code, kCodes[p.guest], 3)) {
			memcpy(code, p.as, 3);
			return p.flags;
		}
	return {};
}

bool MenuGunCode(uint8_t* code, uint8_t mask) {
	uint32_t size, capacity;
	memcpy(&size, code + 16, 4);
	memcpy(&capacity, code + 20, 4);
	if (!(mask >> kMGM & 1) || size != 3 || capacity >= 16 || memcmp(code, kCodes[kMGM], 3)) return false;
	memcpy(code, "YOS", 3);
	return true;
}

float ColeGlow(float pulse) {
	// The module's constants, bit for bit (0.05 is 0x3D4CCCCC there).
	return pulse <= 0.0f ? 0.0f : (pulse - 0.01f) / 0.049999997f * 0.3f + 0.1f;
}

void CopyVftable(const void* const* vftable, const void* (&copy)[kVftableCopy]) {
	memcpy(copy, vftable - 1, sizeof copy);
}

uint8_t PresentGuests(bool (*exists)(const char* relative)) {
	uint8_t mask = 0;
	for (uint8_t g = 0; g < kGuestCount; ++g) {
		char bac[64], model[64];
		sprintf_s(bac, "resource\\CMN\\battle\\chara\\%s\\%s.bac", kCodes[g], kCodes[g]);
		sprintf_s(model, "resource\\CMN\\battle\\chara\\%s\\%s_01.obj.emo", kCodes[g], kCodes[g]);
		if (exists(bac) && exists(model)) mask |= 1 << g;
	}
	return mask;
}

std::vector<Write> SiteWrites(const Site* sites, size_t count, uint8_t mask, uintptr_t base) {
	std::vector<Write> writes;
	for (size_t i = 0; i < count; ++i)
		if (Wanted(sites[i].guest, mask)) writes.push_back(ByteWrite(sites[i], base));
	return writes;
}

std::vector<Write> CodeWrites(const Sites& sites, uint8_t mask, uintptr_t base) {
	std::vector<Write> writes;
	const auto rebase = [base](uintptr_t va) { return static_cast<uint32_t>(base + (va - kImageBase)); };
	for (uint8_t g = 0; g < kGuestCount; ++g) {
		if (!(mask >> g & 1)) continue;
		if (memcmp(reinterpret_cast<const char*>(rebase(sites.codeStrings[g])), kCodes[g], 4)) return {};
		writes.push_back(PointerWrite(rebase(sites.codeTable) + 4 * sites.codeIndex[g], rebase(sites.unknownCode),
		                              rebase(sites.codeStrings[g])));
	}
	return writes;
}

const char* Name(State state) {
	return state == State::On ? "on" : state == State::Failed ? "failed" : "off";
}

} // namespace sfxt::guests
