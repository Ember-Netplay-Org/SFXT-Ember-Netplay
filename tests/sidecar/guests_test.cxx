// The guest characters (GUESTS, Guests.hxx): the Community site table, the gate files, and each feature's writes made
// on a read-only image of our own that holds the Community bytes at their VAs (all or nothing, put back by UndoAll).
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <set>
#include <string>

#include "Guests.hxx"
#include "OnlineBuild.hxx"
#include "test_support.hxx"

using namespace sfxt;
using namespace sfxt::guests;

namespace {

const Sites& Community() {
	const OnlineBuild* b = FindOnlineBuild("Community Fix v1.1");
	CHECK(b != nullptr && b->guests != nullptr);
	return *b->guests;
}

// A fake SFTK.exe image: 12 MiB from VA 0x400000, the Community bytes at every site, read-only and executable.
class Image {
public:
	static constexpr size_t kSize = 0xC00000;
	Image() {
		base_ = static_cast<uint8_t*>(VirtualAlloc(nullptr, kSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
		CHECK(base_ != nullptr);
		const Sites& s = Community();
		for (size_t i = 0; i < s.selectCount; ++i) memcpy(At(s.select[i].va), s.select[i].orig, s.select[i].size);
		for (uint8_t g = 0; g < kGuestCount; ++g) memcpy(At(s.codeStrings[g]), kCodes[g], 4);
		memcpy(At(s.unknownCode), "UKN", 4);
		for (int i = 0; i < 55; ++i) Pointer(s.codeTable + 4 * i, i == 19 || i == 45 || i >= 52 ? s.unknownCode : 0xE00000 + 4 * i);
		Protect(PAGE_EXECUTE_READ);
	}
	~Image() { VirtualFree(base_, 0, MEM_RELEASE); }
	uintptr_t Base() const { return reinterpret_cast<uintptr_t>(base_); }
	uint8_t* At(uintptr_t va) { return base_ + (va - 0x400000); }
	uint32_t Rebased(uintptr_t va) { return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(At(va))); }
	uint32_t Read(uintptr_t va) {
		uint32_t v;
		memcpy(&v, At(va), 4);
		return v;
	}
	void Pointer(uintptr_t va, uintptr_t target) {
		const uint32_t v = Rebased(target);
		memcpy(At(va), &v, 4);
	}
	void Protect(DWORD protect) {
		DWORD old;
		CHECK(VirtualProtect(base_, kSize, protect, &old));
	}
	DWORD Protection(uintptr_t va) {
		MEMORY_BASIC_INFORMATION info{};
		VirtualQuery(At(va), &info, sizeof info);
		return info.Protect;
	}

private:
	uint8_t* base_;
};

constexpr uint8_t kAll = (1 << kGuestCount) - 1;

void SiteTableIsSound() {
	const Sites& s = Community();
	std::set<uintptr_t> bytes;
	for (size_t i = 0; i < s.selectCount; ++i) {
		const Site& site = s.select[i];
		CHECK(site.size >= 1 && site.size <= kMaxSiteBytes);
		CHECK(site.guest < kGuestCount || site.guest == kAnyGuest);
		CHECK(memcmp(site.orig, site.patched, site.size) != 0);
		for (uint8_t k = 0; k < site.size; ++k) CHECK(bytes.insert(site.va + k).second); // no two sites overlap
	}
	CHECK_EQ(s.codeIndex[kMGM], uint8_t{19});
	CHECK_EQ(s.codeIndex[kPCM], uint8_t{45});
	CHECK_EQ(s.codeIndex[kWHC], uint8_t{52});
	CHECK_EQ(s.codeIndex[kBLC], uint8_t{53});
	CHECK_EQ(s.codeIndex[kCMG], uint8_t{54});
	// Two of the WHC/BLC/CMG rows, byte for byte (the research's F2 table).
	CHECK_EQ(s.select[0].va, uintptr_t{0x9BE42C});
	CHECK_EQ(s.select[3].va, uintptr_t{0x9BECDC});
	CHECK_EQ(s.select[3].orig[0], uint8_t{0x75});
	CHECK_EQ(s.select[3].patched[0], uint8_t{0xEB});
}

std::set<std::string> g_files;
bool Exists(const char* relative) {
	return g_files.count(relative) != 0;
}

void GateFilesPickTheGuests() {
	g_files.clear();
	CHECK_EQ(PresentGuests(Exists), uint8_t{0});
	g_files = {"resource\\CMN\\battle\\chara\\WHC\\WHC.bac", "resource\\CMN\\battle\\chara\\WHC\\WHC_01.obj.emo",
		"resource\\CMN\\battle\\chara\\PCM\\PCM.bac", // the model missing: not there
		"resource\\CMN\\battle\\chara\\CMG\\CMG_01.obj.emo", "resource\\CMN\\battle\\chara\\CMG\\CMG.bac"};
	CHECK_EQ(PresentGuests(Exists), uint8_t(1 << kWHC | 1 << kCMG));
}

void SelectSitesForTheMask() {
	const Sites& s = Community();
	Image image;
	const auto writes = SiteWrites(s.select, s.selectCount, 1 << kBLC, image.Base());
	CHECK_EQ(writes.size(), size_t{2}); // the roster builder's and "is selectable"'s
	CHECK(SiteWrites(s.select, s.selectCount, 0, image.Base()).empty());
	CHECK_EQ(SiteWrites(s.select, s.selectCount, kAll, image.Base()).size(), s.selectCount);
}

void FeatureGoesInWhole() {
	const Sites& s = Community();
	Image image;
	const uint8_t mask = 1 << kWHC | 1 << kBLC | 1 << kCMG;
	auto writes = SiteWrites(s.select, s.selectCount, mask, image.Base());
	CHECK(WriteAll(writes) == Outcome::On);
	for (size_t i = 0; i < s.selectCount; ++i) CHECK(!memcmp(image.At(s.select[i].va), s.select[i].patched, s.select[i].size));
	CHECK_EQ(image.Protection(s.select[0].va), static_cast<DWORD>(PAGE_EXECUTE_READ));
	// Again: the bytes are the patched ones now, so nothing is written.
	size_t bad = 99;
	CHECK(WriteAll(writes, &bad) == Outcome::Unknown);
	CHECK_EQ(bad, size_t{0});
	UndoAll(writes);
	for (size_t i = 0; i < s.selectCount; ++i) CHECK(!memcmp(image.At(s.select[i].va), s.select[i].orig, s.select[i].size));
}

void OtherBytesWriteNothing() {
	const Sites& s = Community();
	Image image;
	// The last site holds something else (another build, or patched by someone): not one site is written.
	image.Protect(PAGE_READWRITE);
	*image.At(s.select[s.selectCount - 1].va) = 0x90;
	image.Protect(PAGE_EXECUTE_READ);
	auto writes = SiteWrites(s.select, s.selectCount, kAll, image.Base());
	size_t bad = 0;
	CHECK(WriteAll(writes, &bad) == Outcome::Unknown);
	CHECK_EQ(bad, s.selectCount - 1);
	for (size_t i = 0; i + 1 < s.selectCount; ++i) CHECK(!memcmp(image.At(s.select[i].va), s.select[i].orig, s.select[i].size));
}

void CodesPointAtTheExeStrings() {
	const Sites& s = Community();
	Image image;
	const uint8_t mask = 1 << kWHC | 1 << kBLC | 1 << kCMG;
	auto writes = CodeWrites(s, mask, image.Base());
	CHECK_EQ(writes.size(), size_t{3});
	CHECK(WriteAll(writes) == Outcome::On);
	CHECK_EQ(image.Read(s.codeTable + 4 * 52), image.Rebased(0xE0D2BC));
	CHECK_EQ(image.Read(s.codeTable + 4 * 53), image.Rebased(0xE0D2C0));
	CHECK_EQ(image.Read(s.codeTable + 4 * 54), image.Rebased(0xE0D2B8));
	CHECK_EQ(image.Read(s.codeTable + 4 * 19), image.Rebased(s.unknownCode)); // MGM and PCM not asked for
	CHECK_EQ(image.Read(s.codeTable + 4 * 45), image.Rebased(s.unknownCode));
	CHECK_EQ(image.Read(s.codeTable + 4 * 51), image.Rebased(0xE00000 + 4 * 51));
	UndoAll(writes);
	CHECK_EQ(image.Read(s.codeTable + 4 * 52), image.Rebased(s.unknownCode));
	// A code string that is not where the table says: no writes at all.
	image.Protect(PAGE_READWRITE);
	memcpy(image.At(s.codeStrings[kBLC]), "XXX", 4);
	CHECK(CodeWrites(s, mask, image.Base()).empty());
	CHECK_EQ(CodeWrites(s, 1 << kWHC, image.Base()).size(), size_t{1});
}

void StateNames() {
	CHECK_EQ(std::string(Name(State::On)), std::string("on"));
	CHECK_EQ(std::string(Name(State::Off)), std::string("off"));
	CHECK_EQ(std::string(Name(State::Failed)), std::string("failed"));
}

} // namespace

int main() {
	SiteTableIsSound();
	GateFilesPickTheGuests();
	SelectSitesForTheMask();
	FeatureGoesInWhole();
	OtherBytesWriteNothing();
	CodesPointAtTheExeStrings();
	StateNames();
	std::puts("SfxtGuests: ok");
	return 0;
}
