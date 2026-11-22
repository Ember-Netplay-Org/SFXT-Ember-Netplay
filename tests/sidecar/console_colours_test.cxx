// The console colour customs (COLOURS, ConsoleColours.hxx): the table Ember builds from the game's 40 rows, the 16
// swatches written into a palette as the game's builder leaves it, and the table fill's sites patched on a read-only
// executable page laid out as the Community builds have them (the instructions around each site, at the offsets
// OnlineBuild gives; ADDRESSES.md "COLOURS").
#include <windows.h>

#include <cstdio>
#include <cstring>

#include "ConsoleColours.hxx"
#include "OnlineBuild.hxx"
#include "test_support.hxx"

using namespace sfxt;
using namespace sfxt::colours;

namespace {

constexpr uint32_t kTitle = 0x43430FA5;

// The Community table's rows (0xF3EA58): ten packs of four colour ids, each with its item and offer.
void GameTable(DlcRow (&rows)[kGameRows]) {
	struct {
		uint32_t item, first, offer;
	} const packs[] = {{0x70, 4, 0x0ECF0001}, {0x71, 16, 0x0ECF0060}, {0x72, 28, 0x0ECF0061}, {0x73, 40, 0x0ECF0062},
		{0x74, 8, 0x0ECF0063}, {0x75, 20, 0x0ECF0064}, {0x76, 32, 0x0ECF0065}, {0x7B, 44, 0x0ECF0005},
		{0x7C, 48, 0x0ECF0066}, {0x7D, 52, 0x0ECF0067}};
	size_t i = 0;
	for (const auto& p : packs)
		for (uint32_t k = 0; k < 4; ++k) rows[i++] = {p.item, p.first + k, p.offer, kTitle};
}

void TableAddsTheFourPacks() {
	DlcRow game[kGameRows], table[kRows];
	GameTable(game);
	CHECK(BuildTable(game, table));
	CHECK(!memcmp(table, game, sizeof game));
	const struct {
		uint32_t item, first, offer;
	} added[] = {{0x77, 12, 0x0ECF0085}, {0x78, 24, 0x0ECF0086}, {0x79, 36, 0x0ECF0087}, {0x7E, 56, 0x0ECF0088}};
	size_t i = kGameRows;
	for (const auto& p : added)
		for (uint32_t k = 0; k < 4; ++k, ++i) {
			CHECK_EQ(table[i].item, p.item);
			CHECK_EQ(table[i].colour, p.first + k);
			CHECK_EQ(table[i].offer, p.offer);
			CHECK_EQ(table[i].title, kTitle);
		}
	CHECK_EQ(i, kRows);
	// Every colour id 4..59 is sold exactly once.
	for (uint32_t id = 4; id < 60; ++id) {
		int n = 0;
		for (const DlcRow& r : table) n += r.colour == id;
		CHECK_EQ(n, 1);
	}
}

void OtherTablesAreRefused() {
	DlcRow game[kGameRows], table[kRows];
	memset(table, 0xAB, sizeof table);
	DlcRow untouched[kRows];
	memcpy(untouched, table, sizeof table);
	GameTable(game);
	game[7].colour = 13; // an id Ember adds is already sold
	CHECK(!BuildTable(game, table));
	GameTable(game);
	game[3].title = 0x12345678; // another title's rows
	CHECK(!BuildTable(game, table));
	GameTable(game);
	game[0].colour = 70; // past the 64 swatches
	CHECK(!BuildTable(game, table));
	CHECK(!memcmp(table, untouched, sizeof table));
}

// The palette as 0x620B0B leaves it on the PC exe: kind -1 everywhere (0x801240's memset), the 48 PC swatches filled,
// the 16 console ones all zero.
struct Palette {
	float rgba[kPaletteSize][4] = {};
	int32_t kind[kPaletteSize];
	float extra3[kPaletteSize][3] = {};
	Palette() {
		for (size_t i = 0; i < kPaletteSize; ++i) {
			kind[i] = kPlain;
			const bool blank = (i >= 10 && i <= 13) || (i >= 22 && i <= 25) || (i >= 34 && i <= 37) || (i >= 54 && i <= 57);
			if (!blank) rgba[i][0] = rgba[i][1] = rgba[i][2] = rgba[i][3] = 0.5f;
		}
	}
};

void SwatchesFillTheBlanks() {
	Palette p;
	Palette before;
	CHECK_EQ(FillSwatches(p.rgba, p.kind, p.extra3), 16);
	for (size_t i : {size_t{0}, size_t{9}, size_t{14}, size_t{53}, size_t{58}, size_t{63}})
		CHECK(!memcmp(p.rgba[i], before.rgba[i], sizeof p.rgba[i]));
	CHECK(p.rgba[10][0] == 0.65f && p.rgba[10][1] == 0.25f && p.rgba[10][2] == 0.22f && p.rgba[10][3] == 0.40f);
	CHECK(p.rgba[37][0] == 0.75f && p.rgba[37][3] == 0.45f);
	CHECK_EQ(p.kind[10], kPlain);
	CHECK_EQ(p.kind[37], kPlain);
	// 54-57 (colour ids 56-59) are the shaded kind of 50-53, with their extra3.
	for (size_t i = 54; i <= 57; ++i) {
		CHECK_EQ(p.kind[i], kShadedExtra3);
		CHECK(p.extra3[i][0] == 0.5f && p.extra3[i][1] == 0.2f && p.extra3[i][2] == 0.1f);
		CHECK(p.rgba[i][0] == 1.0f && p.rgba[i][3] == 0.60f);
	}
	CHECK(p.extra3[13][0] == 0.0f);
	// A second run finds nothing blank.
	CHECK_EQ(FillSwatches(p.rgba, p.kind, p.extra3), 0);
}

void FilledSwatchesAreKept() {
	Palette p;
	p.rgba[11][2] = 0.3f; // something filled 11 already
	p.kind[55] = 0;       // and gave 55 a kind
	CHECK_EQ(FillSwatches(p.rgba, p.kind, p.extra3), 14);
	CHECK(p.rgba[11][0] == 0.0f && p.rgba[11][2] == 0.3f);
	CHECK(p.rgba[55][0] == 0.0f && p.kind[55] == 0);
}

// A read-only executable page with the table fill's instructions at their offsets from the bound's imm8, as in
// 0x622C00 on 13d70093 and fc1d9604.
class FillPage {
public:
	explicit FillPage(const OnlineBuild& b) : base_(b.colourTableBound - kBefore) {
		page_ = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
		CHECK(page_ != nullptr);
		memset(page_, 0xCC, 4096);
		const uint8_t bound[] = {0x83, 0xBD, 0xA0, 0xFE, 0xFF, 0xFF, 0x28}; // cmp [ebp-160h], 28h
		memcpy(At(b.colourTableBound) - 6, bound, sizeof bound);
		Ref(b.colourIdRef, {0x66, 0x8B, 0x80}, 0xF3EA5C);   // mov ax, [eax+0F3EA5Ch]
		Ref(b.colourOfferRef, {0x8B, 0x88}, 0xF3EA60);      // mov ecx, [eax+0F3EA60h]
		Ref(b.colourTitleRef, {0x8B, 0x80}, 0xF3EA64);      // mov eax, [eax+0F3EA64h]
		Ref(b.colourItemRef, {0x8B, 0x80}, 0xF3EA58);       // mov eax, [eax+0F3EA58h]
		DWORD old;
		CHECK(VirtualProtect(page_, 4096, PAGE_EXECUTE_READ, &old));
	}
	~FillPage() { VirtualFree(page_, 0, MEM_RELEASE); }
	uint8_t* At(uintptr_t va) { return page_ + (va - base_); }
	uint32_t Imm(uintptr_t va) {
		uint32_t v;
		memcpy(&v, At(va), 4);
		return v;
	}
	TableSites Sites(const OnlineBuild& b) {
		return {At(b.colourTableBound), {At(b.colourItemRef), At(b.colourIdRef), At(b.colourOfferRef), At(b.colourTitleRef)}};
	}
	DWORD Protection() const {
		MEMORY_BASIC_INFORMATION info{};
		VirtualQuery(page_, &info, sizeof info);
		return info.Protect;
	}

private:
	static constexpr uintptr_t kBefore = 16;
	template <size_t N> void Ref(uintptr_t va, const uint8_t (&opcode)[N], uint32_t imm) {
		memcpy(At(va) - N, opcode, N);
		memcpy(At(va), &imm, 4);
	}
	uintptr_t base_;
	uint8_t* page_;
};

void TableSitesArePatched() {
	const OnlineBuild* b = FindOnlineBuild("Community Fix v1.1");
	CHECK(b != nullptr);
	CHECK(b->colourTableBound < b->colourIdRef && b->colourItemRef - b->colourTableBound < 0x100); // one fill, one page
	FillPage page(*b);
	const uint32_t own = 0x10203040;
	CHECK(PatchTable(page.Sites(*b), 0xF3EA58, own) == TablePatch::Patched);
	CHECK_EQ(*page.At(b->colourTableBound), uint8_t{56});
	CHECK_EQ(page.Imm(b->colourItemRef), own);
	CHECK_EQ(page.Imm(b->colourIdRef), own + 4);
	CHECK_EQ(page.Imm(b->colourOfferRef), own + 8);
	CHECK_EQ(page.Imm(b->colourTitleRef), own + 12);
	CHECK_EQ(*(page.At(b->colourTitleRef) - 1), uint8_t{0x80}); // the opcodes around them are untouched
	CHECK_EQ(page.Protection(), static_cast<DWORD>(PAGE_EXECUTE_READ));
	// A second run finds other bytes (the bound is 56): nothing written.
	CHECK(PatchTable(page.Sites(*b), 0xF3EA58, 0x50607080) == TablePatch::Unknown);
	CHECK_EQ(page.Imm(b->colourItemRef), own);
}

void OtherBytesAreLeftAlone() {
	const OnlineBuild* b = FindOnlineBuild("Community Fix v1.1");
	FillPage page(*b);
	// The table somewhere else (another build's layout): every site keeps its bytes.
	CHECK(PatchTable(page.Sites(*b), 0xF44A58, 0x10203040) == TablePatch::Unknown);
	CHECK_EQ(*page.At(b->colourTableBound), uint8_t{40});
	CHECK_EQ(page.Imm(b->colourItemRef), uint32_t{0xF3EA58});
	CHECK_EQ(page.Imm(b->colourTitleRef), uint32_t{0xF3EA64});
}

void SteamIsNotPorted() {
	const OnlineBuild* s = FindOnlineBuild("Steam");
	CHECK(s != nullptr);
	CHECK_EQ(s->colourPalette, uintptr_t{0});
}

} // namespace

int main() {
	TableAddsTheFourPacks();
	OtherTablesAreRefused();
	SwatchesFillTheBlanks();
	FilledSwatchesAreKept();
	TableSitesArePatched();
	OtherBytesAreLeftAlone();
	SteamIsNotPorted();
	std::puts("SfxtConsoleColours: ok");
	return 0;
}
