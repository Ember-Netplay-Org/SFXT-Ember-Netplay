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
