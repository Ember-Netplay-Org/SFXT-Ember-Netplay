// The guest characters (GUESTS, Guests.hxx): the Community site table, the gate files, and each feature's writes made
// on a read-only image of our own that holds the Community bytes at their VAs (all or nothing, put back by UndoAll).
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <set>
#include <string>

#include "Guests.hxx"
#include "test_support.hxx"

using namespace sfxt;
using namespace sfxt::guests;

namespace {

const Sites& Community() {
	const Sites* sites = SitesFor(game::ExeBuild::Community);
	CHECK(sites != nullptr);
	CHECK(SitesFor(game::ExeBuild::Steam) == nullptr); // not ported
	return *sites;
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
		for (size_t i = 0; i < s.loadCount; ++i) memcpy(At(s.load[i].va), s.load[i].orig, s.load[i].size);
		for (size_t i = 0; i < s.cacheCount; ++i) memcpy(At(s.cache[i].va), s.cache[i].orig, s.cache[i].size);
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

uint32_t At(const uint8_t* p, size_t offset) {
	uint32_t v;
	memcpy(&v, p + offset, 4);
	return v;
}

void SiteTableIsSound() {
	const Sites& s = Community();
	std::set<uintptr_t> bytes;
	const auto byteSites = [&](const Site* sites, size_t count) {
		for (size_t i = 0; i < count; ++i) {
			const Site& site = sites[i];
			CHECK(site.size >= 1 && site.size <= kMaxSiteBytes);
			CHECK(site.guest < kGuestCount || site.guest == kAnyGuest);
			CHECK(memcmp(site.orig, site.patched, site.size) != 0);
			for (uint8_t k = 0; k < site.size; ++k) CHECK(bytes.insert(site.va + k).second); // no two sites overlap
		}
	};
	byteSites(s.select, s.selectCount);
	byteSites(s.load, s.loadCount);
	byteSites(s.cache, s.cacheCount);
	byteSites(s.story, s.storyCount);
	CHECK_EQ(s.storyCount, size_t{2});
	CHECK_EQ(s.story[0].patched[0], uint8_t(kMegaManTeam));
	CHECK_EQ(s.story[1].patched[0], uint8_t(kPacManTeam));
	CHECK_EQ(s.cacheCount, size_t{5});
	for (const Site* hook : {&s.propRemap, &s.propCtorCall, &s.menuGun, &s.bonesBlendCall, &s.bonesMissing, &s.textureAliases,
	                         &s.storyTeamsCall}) {
		CHECK(hook->size >= 5 && hook->size <= kMaxSiteBytes);
		for (uint8_t k = 0; k < hook->size; ++k) CHECK(bytes.insert(hook->va + k).second);
	}
	CHECK_EQ(s.selectCount, size_t{17});
	CHECK_EQ(s.loadCount, size_t{8});
	// The two six-byte rows: `jnz rel32` becomes `jmp rel32` to the same target.
	for (size_t i = 0; i < s.selectCount; ++i)
		if (s.select[i].size == 6) {
			int32_t jnz, jmp;
			memcpy(&jnz, s.select[i].orig + 2, 4);
			memcpy(&jmp, s.select[i].patched + 1, 4);
			CHECK_EQ(s.select[i].va + 6 + jnz, s.select[i].va + 5 + jmp);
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
	CHECK_EQ(SiteWrites(s.select, s.selectCount, 1 << kMGM, image.Base()).size(), size_t{5});
	CHECK_EQ(SiteWrites(s.select, s.selectCount, 1 << kPCM, image.Base()).size(), size_t{6});
	CHECK_EQ(SiteWrites(s.load, s.loadCount, 1 << kPCM, image.Base()).size(), size_t{4});
	auto load = SiteWrites(s.load, s.loadCount, kAll, image.Base());
	CHECK(WriteAll(load) == Outcome::On);
	CHECK_EQ(*image.At(0x8C614B), uint8_t{0xEB});
	UndoAll(load);
	CHECK_EQ(*image.At(0x8C614B), uint8_t{0x74});
	CHECK(SiteWrites(s.select, s.selectCount, 0, image.Base()).empty());
	CHECK_EQ(SiteWrites(s.select, s.selectCount, kAll, image.Base()).size(), s.selectCount);
}

void FeatureGoesInWhole() {
	const Sites& s = Community();
	Image image;
	const uint8_t mask = 1 << kWHC | 1 << kBLC | 1 << kCMG;
	auto writes = SiteWrites(s.select, s.selectCount, mask, image.Base());
	CHECK_EQ(writes.size(), size_t{6});
	CHECK(WriteAll(writes) == Outcome::On);
	for (const Write& w : writes) CHECK(!memcmp(w.at, w.to, w.size));
	CHECK_EQ(*image.At(0x7E0274), uint8_t{0x05}); // Mega Man's: not asked for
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

// An MSVC std::string as the factory's copy holds it: chars inline, size at +16, capacity at +20.
struct Code {
	uint8_t bytes[24]{};
	explicit Code(const char* text, uint32_t capacity = 15) {
		const uint32_t size = static_cast<uint32_t>(strlen(text));
		memcpy(bytes, text, size + 1);
		memcpy(bytes + 16, &size, 4);
		memcpy(bytes + 20, &capacity, 4);
	}
	std::string Text() const { return reinterpret_cast<const char*>(bytes); }
};

void PropsRemapTheFactoryCopy() {
	const struct {
		const char* code;
		const char* as;
		bool unflipped, cole;
	} rows[] = {{"WHC", "CDY", true, false}, {"BLC", "CDY", true, false}, {"CMG", "CDY", false, true},
		{"MGM", "YOS", false, false}, {"PCM", "CDY", false, false}};
	for (const auto& r : rows) {
		Code code(r.code);
		const PropFlags flags = RemapCode(code.bytes, kAll);
		CHECK_EQ(code.Text(), std::string(r.as));
		CHECK_EQ(flags.unflipped, r.unflipped);
		CHECK_EQ(flags.cole, r.cole);
	}
	// The base characters, a guest not in the mask, and any other string: untouched, no flags.
	for (const char* other : {"CDY", "RYU", "YOS", "WH", "WHCX"}) {
		Code code(other);
		const PropFlags flags = RemapCode(code.bytes, kAll);
		CHECK_EQ(code.Text(), std::string(other));
		CHECK(!flags.unflipped && !flags.cole);
	}
	Code kuro("BLC");
	CHECK(!RemapCode(kuro.bytes, 1 << kWHC).unflipped);
	CHECK_EQ(kuro.Text(), std::string("BLC"));
	Code heap("WHC", 31); // capacity 16 or more: the chars are on the heap, not read
	CHECK(!RemapCode(heap.bytes, kAll).unflipped);
}

void MenuGunIsYoshimitsus() {
	Code megaMan("MGM");
	CHECK(MenuGunCode(megaMan.bytes, kAll));
	CHECK_EQ(megaMan.Text(), std::string("YOS"));
	for (const char* other : {"CMG", "PCM", "YOS", "RYU"}) {
		Code code(other);
		CHECK(!MenuGunCode(code.bytes, kAll));
		CHECK_EQ(code.Text(), std::string(other));
	}
	Code off("MGM");
	CHECK(!MenuGunCode(off.bytes, 1 << kPCM));
	CHECK_EQ(off.Text(), std::string("MGM"));
}

void PropSitesAndTheirCopies() {
	const Sites& s = Community();
	// The factory's call at 0x8C7679 is the call of the constructor the copies are built behind.
	int32_t rel;
	memcpy(&rel, s.propCtorCall.orig + 1, 4);
	CHECK_EQ(s.propCtorCall.orig[0], uint8_t{0xE8});
	CHECK_EQ(s.propCtorCall.va + 5 + rel, s.cdyCtor);
	CHECK_EQ(s.propRemap.size, uint8_t{7});
	memcpy(&rel, s.bonesBlendCall.orig + 1, 4);
	CHECK_EQ(s.bonesBlendCall.va + 5 + rel, s.poseBlend); // the blend call calls the blend
	CHECK_EQ(s.bonesMissing.size, uint8_t{15});
	// The stub goes where the branch's own short jump does, not to va + size (the found bone's memcpy).
	CHECK_EQ(s.bonesMissing.orig[s.bonesMissing.size - 2], uint8_t{0xEB});
	CHECK_EQ(s.bonesMissingDone, s.bonesMissing.va + s.bonesMissing.size + static_cast<int8_t>(s.bonesMissing.orig[s.bonesMissing.size - 1]));
	CHECK(s.bonesMissingDone != s.bonesMissing.va + s.bonesMissing.size);
	memcpy(&rel, s.storyTeamsCall.orig + 1, 4);
	CHECK_EQ(s.storyTeamsCall.va + 5 + rel, s.storyTeamsBuild);
	CHECK_EQ(s.textureAliases.size, uint8_t{16});
	Image image;
	static int target;
	const Write jump = HookWrite(s.propRemap, image.Base(), &target);
	CHECK_EQ(jump.to[0], uint8_t{0xE9});
	memcpy(&rel, jump.to + 1, 4);
	CHECK_EQ(reinterpret_cast<uintptr_t>(jump.at) + 5 + rel, reinterpret_cast<uintptr_t>(&target));
	CHECK(jump.to[5] == 0x90 && jump.to[6] == 0x90);
	CHECK(!memcmp(jump.from, s.propRemap.orig, 7));
	const Write call = HookWrite(s.propCtorCall, image.Base(), &target, true);
	CHECK_EQ(call.to[0], uint8_t{0xE8});
	CHECK_EQ(call.size, uint8_t{5});
	// A vftable copy keeps the RTTI locator in front.
	const void* vftable[kVftableCopy];
	for (size_t i = 0; i < kVftableCopy; ++i) vftable[i] = reinterpret_cast<const void*>(0x1000 + i);
	const void* copy[kVftableCopy];
	CopyVftable(vftable + 1, copy);
	CHECK(!memcmp(copy, vftable, sizeof copy));
}

void ColeGlowScales() {
	CHECK_EQ(ColeGlow(0.0f), 0.0f);
	CHECK_EQ(ColeGlow(-1.0f), 0.0f);
	const float g = ColeGlow(0.06f);
	CHECK(g > 0.3999f && g < 0.4001f);
	CHECK_EQ(kUnflipped[0] * kUnflipped[1] * kUnflipped[2] * kUnflipped[3], 1.0f);
}

void BoneMapIsTheModules() {
	int pairs = 0;
	for (int bone = 0; bone < kPacManModelBones; ++bone)
		if (BoneSource(bone) >= 0) ++pairs;
	CHECK_EQ(pairs, kBonePairs);
	CHECK_EQ(BoneSource(66), 1);
	CHECK_EQ(BoneSource(67), 7);
	CHECK_EQ(BoneSource(103), 43);
	CHECK_EQ(BoneSource(104), 2);
	CHECK_EQ(BoneSource(108), 6);
	CHECK_EQ(BoneSource(196), 48);
	CHECK_EQ(BoneSource(198), 50);
	CHECK_EQ(BoneSource(65), -1);
	CHECK_EQ(BoneSource(109), -1);
	CHECK_EQ(BoneSource(199), -1);
	for (int bone = 0; bone < kPacManModelBones; ++bone) CHECK(BoneSource(bone) < kPacManAuxBones);
}

void PosesArePerFighter() {
	PoseStore store;
	int body1, body2, aux1, aux2;
	CHECK(store.Find(&body1) == nullptr);
	// A mirror match: two Pac-Men, each motion noted before its own copy, both copies after both notes.
	store.Set(&body1, &aux1);
	store.Set(&body2, &aux2);
	CHECK(store.Find(&body1) == &aux1);
	CHECK(store.Find(&body2) == &aux2);
	CHECK(store.Last() == &aux2);
	// A fighter that is no longer Pac-Man's pose drops its entry; the other keeps its own.
	store.Set(&body1, nullptr);
	CHECK(store.Find(&body1) == nullptr);
	CHECK(store.Find(&body2) == &aux2);
	CHECK(store.Find(nullptr) == nullptr);
	// Full: the oldest slot is reused, never an unbounded list.
	int bodies[PoseStore::kSlots + 2], aux;
	for (int& b : bodies) store.Set(&b, &aux);
	CHECK(store.Find(&bodies[PoseStore::kSlots + 1]) == &aux);
	int found = 0;
	for (int& b : bodies) found += store.Find(&b) != nullptr;
	CHECK_EQ(found, static_cast<int>(PoseStore::kSlots));
	// A new battle: nothing of the old one, not even the last pose.
	store.Clear();
	CHECK(store.Find(&bodies[PoseStore::kSlots + 1]) == nullptr);
	CHECK(store.Last() == nullptr);
}

// A fake VirtualQuery over two regions of a buffer, counting its calls.
uint8_t g_memory[0x3000];
int g_queriesMade;
bool FakeQuery(const void* at, const void** begin, const void** end) {
	++g_queriesMade;
	const uint8_t* a = static_cast<const uint8_t*>(at);
	if (a >= g_memory && a < g_memory + 0x1000) return *begin = g_memory, *end = g_memory + 0x1000, true;
	if (a >= g_memory + 0x2000 && a < g_memory + 0x3000) return *begin = g_memory + 0x2000, *end = g_memory + 0x3000, true;
	return false; // the gap is not readable
}

void ChecksQueryOncePerRegion() {
	ReadableRanges ranges;
	g_queriesMade = 0;
	// A Pac-Man battle's worth of bone checks in one region: one query.
	for (int frame = 0; frame < 600; ++frame)
		for (int bone = 0; bone < 46; ++bone) CHECK(CachedReadable(ranges, g_memory + 0x100 + 16 * bone, 64, FakeQuery));
	CHECK_EQ(g_queriesMade, 1);
	CHECK(CachedReadable(ranges, g_memory + 0x2100, 8, FakeQuery));
	CHECK_EQ(g_queriesMade, 2);
	CHECK(CachedReadable(ranges, g_memory + 0x2200, 8, FakeQuery));
	CHECK_EQ(g_queriesMade, 2);
	// Bytes past a region's end, the gap and null are never readable; the gap is asked each time (never cached).
	CHECK(!CachedReadable(ranges, g_memory + 0xFF0, 64, FakeQuery));
	CHECK(!CachedReadable(ranges, g_memory + 0x1800, 4, FakeQuery));
	CHECK(!CachedReadable(ranges, g_memory + 0x1800, 4, FakeQuery));
	CHECK(!CachedReadable(ranges, nullptr, 4, FakeQuery));
	CHECK(ranges.Covers(g_memory + 0xFC0, 64));
	CHECK(!ranges.Covers(g_memory + 0xFC1, 64));
	// A new battle forgets the regions.
	ranges.Clear();
	CHECK(!ranges.Covers(g_memory + 0x100, 4));
	// Full: the oldest region goes, the cache stays bounded.
	static uint8_t many[ReadableRanges::kRanges + 4][16];
	for (auto& m : many) ranges.Add(m, m + 16);
	CHECK(ranges.Covers(many[ReadableRanges::kRanges + 3], 16));
	CHECK(!ranges.Covers(many[0], 16));
}

void MatchStartEmptiesEveryCache() {
	ReadableRanges readable;
	Verdicts motions, skeletons, otherAux;
	int motion, skeleton, aux;
	static uint8_t region[64];
	readable.Add(region, region + sizeof region);
	motions.Set(&motion, true);
	skeletons.Set(&skeleton, true);
	otherAux.Set(&aux, false);
	ClearBoneCaches(readable, motions, skeletons, otherAux);
	bool verdict;
	CHECK(!readable.Covers(region, 4));
	CHECK(!motions.Find(&motion, verdict));
	CHECK(!skeletons.Find(&skeleton, verdict));
	CHECK(!otherAux.Find(&aux, verdict));
}

void VerdictsArePerPointer() {
	Verdicts v;
	int motion, other, skeleton;
	bool verdict = true;
	CHECK(!v.Find(&motion, verdict));
	v.Set(&motion, true);
	v.Set(&other, false);
	CHECK(v.Find(&motion, verdict) && verdict);
	CHECK(v.Find(&other, verdict) && !verdict);
	CHECK(!v.Find(&skeleton, verdict));
	CHECK(!v.Find(nullptr, verdict));
	v.Set(&other, true);
	CHECK(v.Find(&other, verdict) && verdict);
	v.Clear();
	CHECK(!v.Find(&motion, verdict));
	int keys[Verdicts::kSlots + 3];
	for (int& k : keys) v.Set(&k, true);
	CHECK(v.Find(&keys[Verdicts::kSlots + 2], verdict));
}

void AliasesAreTheOgresThenPacMan() {
	static uint8_t list[kAliases][kAliasEntry];
	BuildAliases(list);
	const auto text = [](const uint8_t* s) { return std::string(reinterpret_cast<const char*>(s)); };
	const auto size = [](const uint8_t* s) { uint32_t v; memcpy(&v, s + 16, 4); return v; };
	const auto capacity = [](const uint8_t* s) { uint32_t v; memcpy(&v, s + 20, 4); return v; };
	CHECK_EQ(text(list[0]), std::string("ogre_A.dds"));
	CHECK_EQ(text(list[0] + 28), std::string("ORG_A"));
	CHECK_EQ(text(list[25]), std::string("ogre_Z.dds"));
	CHECK_EQ(text(list[26]), std::string("packman_0.dds"));
	CHECK_EQ(text(list[26] + 28), std::string("PCM_0"));
	CHECK_EQ(text(list[45]), std::string("packman_19.dds"));
	CHECK_EQ(text(list[45] + 28), std::string("PCM_19"));
	for (const auto& e : list) {
		CHECK_EQ(size(e), static_cast<uint32_t>(text(e).size()));
		CHECK_EQ(size(e + 28), static_cast<uint32_t>(text(e + 28).size()));
		CHECK(size(e) < 16 && capacity(e) == 15 && capacity(e + 28) == 15);
		CHECK(At(e, 24) == 0 && At(e, 52) == 0);
	}
	CHECK_EQ(sizeof list, size_t{46 * 56});
}

void StoryTeamsAddTheTwo() {
	uint8_t game[2][kStoryEntry]{};
	const uint32_t jac = 27, chr = 28, size = 7, capacity = 15;
	memcpy(game[0], &jac, 4);
	memcpy(game[0] + 4, "JAC_BRY", 8);
	memcpy(game[1], &chr, 4);
	memcpy(game[1] + 4, "CHR_LEI", 8);
	for (auto& e : game) {
		memcpy(e + 20, &size, 4);
		memcpy(e + 24, &capacity, 4);
	}
	static uint8_t out[kMaxStoryEntries][kStoryEntry];
	CHECK_EQ(StoryTeams(game[0], game[0] + sizeof game, out, kAll), size_t{4});
	CHECK(!memcmp(out, game, sizeof game));
	CHECK_EQ(At(out[2], 0), kMegaManTeam);
	CHECK_EQ(std::string(reinterpret_cast<const char*>(out[2] + 4)), std::string("MGM"));
	CHECK_EQ(At(out[2], 20), uint32_t{3});
	CHECK_EQ(At(out[2], 24), uint32_t{15});
	CHECK_EQ(At(out[3], 0), kPacManTeam);
	CHECK_EQ(std::string(reinterpret_cast<const char*>(out[3] + 4)), std::string("PCM"));
	CHECK_EQ(StoryTeams(game[0], game[0] + sizeof game, out, 1 << kPCM), size_t{3});
	CHECK_EQ(At(out[2], 0), kPacManTeam);
	// Not a list of 32-byte entries, or too long to add two: the game's own range.
	CHECK_EQ(StoryTeams(game[0], game[0] + 33, out, kAll), size_t{0});
	CHECK_EQ(StoryTeams(game[0], game[0], out, kAll), size_t{0});
	static uint8_t many[31][kStoryEntry];
	CHECK_EQ(StoryTeams(many[0], many[0] + sizeof many, out, kAll), size_t{0});
	CHECK_EQ(StoryTeams(many[0], many[0] + 30 * kStoryEntry, out, kAll), size_t{32});
}

void PresentationSites() {
	const Sites& s = Community();
	CHECK_EQ(s.demoOverlay[0], uintptr_t{0xB98ADA});
	CHECK_EQ(s.demoOverlay[1], uintptr_t{0xB98914});
	CHECK_EQ(s.vsMusic[1] - s.vsMusic[0], uintptr_t{4});
	CHECK_EQ(std::string(kDemoOverlay[0]), std::string("demo_PCM.emz"));
	CHECK_EQ(std::string(kVsMusic[1]), std::string("/ui/sound/BGM_VS_PCM.acb"));
}

void GuestsHaveOneCostume() {
	for (const char* code : kCodes) CHECK(IsGuest(code));
	CHECK(!IsGuest("RYU"));
	CHECK(!IsGuest("MG"));
	CHECK(!IsGuest(""));
	CHECK(!IsGuest(nullptr));
}

void StateNames() {
	CHECK_EQ(std::string(Name(State::On)), std::string("on"));
	CHECK_EQ(std::string(Name(State::Off)), std::string("off"));
	CHECK_EQ(std::string(Name(State::OnNoBones)), std::string("on-nobones"));
}

} // namespace

// F-6: a failed main hook commit withdraws the guests that went in: every feature's bytes back (the last first), off,
// nothing playable; a second withdraw, or one when Apply left them off, does nothing.
void WithdrawPutsEveryFeatureBack() {
	const Sites& s = Community();
	Image image;
	const uint8_t mask = 1 << kWHC | 1 << kBLC | 1 << kCMG;
	std::vector<Feature> features;
	features.push_back({"select", SiteWrites(s.select, s.selectCount, mask, image.Base())});
	features.push_back({"codes", CodeWrites(s, mask, image.Base())});
	for (const Feature& f : features) CHECK(WriteAll(f.writes) == Outcome::On);
	State state = State::On;
	uint8_t playable = mask;
	CHECK(Withdraw(features, state, playable));
	CHECK(state == State::Off);
	CHECK_EQ(playable, uint8_t{0});
	CHECK(features.empty());
	for (size_t i = 0; i < s.selectCount; ++i) CHECK(!memcmp(image.At(s.select[i].va), s.select[i].orig, s.select[i].size));
	CHECK_EQ(image.Read(s.codeTable + 4 * 52), image.Rebased(s.unknownCode));
	CHECK(!Withdraw(features, state, playable)); // off already: nothing to do (and no second log line)
	State onNoBones = State::OnNoBones;
	CHECK(Withdraw(features, onNoBones, playable));
	CHECK(onNoBones == State::Off);
}

int main() {
	SiteTableIsSound();
	GateFilesPickTheGuests();
	SelectSitesForTheMask();
	FeatureGoesInWhole();
	OtherBytesWriteNothing();
	CodesPointAtTheExeStrings();
	PropsRemapTheFactoryCopy();
	PropSitesAndTheirCopies();
	MenuGunIsYoshimitsus();
	BoneMapIsTheModules();
	PosesArePerFighter();
	AliasesAreTheOgresThenPacMan();
	StoryTeamsAddTheTwo();
	ChecksQueryOncePerRegion();
	VerdictsArePerPointer();
	MatchStartEmptiesEveryCache();
	PresentationSites();
	GuestsHaveOneCostume();
	ColeGlowScales();
	StateNames();
	WithdrawPutsEveryFeatureBack();
	std::puts("SfxtGuests: ok");
	return 0;
}
