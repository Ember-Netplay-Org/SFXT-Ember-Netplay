// The console colour customs (ConsoleColours.hxx): Ember's own table rows and swatch values, the table patch and the
// palette hook.
#include "ConsoleColours.hxx"

#include <windows.h>

#include <detours/detours.h>

#include <cstring>

#include "PatchCode.hxx"
#include "Sfxt.hxx"

namespace sfxt::colours {
namespace {

// The four console packs: each sells four consecutive colour ids, the ones the PC palette leaves blank.
struct Pack {
	uint32_t item, firstColour, offer;
};
constexpr Pack kPacks[] = {
	{0x77, 12, 0x0ECF0085},
	{0x78, 24, 0x0ECF0086},
	{0x79, 36, 0x0ECF0087},
	{0x7E, 56, 0x0ECF0088},
};
constexpr uint32_t kPackColours = 4;
static_assert(sizeof kPacks / sizeof *kPacks * kPackColours == kAddedRows, "four packs of four");
constexpr uint32_t kFirstSwatchColour = 2; // swatch i is colour id i + 2

// The console's colours for the blank swatches (palette index = colour id - 2). The last four are the shaded kind the
// palette's 50-53 are, with the same extra3.
struct Swatch {
	uint8_t index;
	float rgba[4];
	bool shaded;
};
constexpr Swatch kSwatches[] = {
	{10, {0.65f, 0.25f, 0.22f, 0.40f}, false}, {11, {0.20f, 0.35f, 0.55f, 0.40f}, false},
	{12, {0.15f, 0.35f, 0.05f, 0.40f}, false}, {13, {0.50f, 0.50f, 0.48f, 0.45f}, false},
	{22, {0.55f, 0.25f, 0.60f, 0.40f}, false}, {23, {0.20f, 0.60f, 0.70f, 0.40f}, false},
	{24, {0.45f, 0.57f, 0.30f, 0.40f}, false}, {25, {0.70f, 0.60f, 0.35f, 0.40f}, false},
	{34, {0.60f, 0.20f, 0.35f, 0.40f}, false}, {35, {0.40f, 0.30f, 0.60f, 0.40f}, false},
	{36, {0.15f, 0.45f, 0.53f, 0.40f}, false}, {37, {0.75f, 0.40f, 0.20f, 0.45f}, false},
	{54, {1.00f, 0.30f, 0.20f, 0.60f}, true},  {55, {1.00f, 0.90f, 0.55f, 0.60f}, true},
	{56, {1.00f, 0.55f, 0.80f, 0.60f}, true},  {57, {1.00f, 0.50f, 0.20f, 0.60f}, true},
};
static_assert(sizeof kSwatches / sizeof *kSwatches == kAddedRows, "one swatch per added row");
constexpr float kShadedExtra[3] = {0.5f, 0.2f, 0.1f};

bool Added(uint32_t colour) {
	for (const Pack& p : kPacks)
		if (colour >= p.firstColour && colour < p.firstColour + kPackColours) return true;
	return false;
}

} // namespace

bool BuildTable(const DlcRow* game, DlcRow (&out)[kRows]) {
	for (size_t i = 0; i < kGameRows; ++i) {
		const uint32_t colour = game[i].colour & 0xFFFF; // the fill reads a u16
		if (game[i].title != game[0].title || colour < kFirstSwatchColour || colour >= kFirstSwatchColour + kPaletteSize ||
		    Added(colour))
			return false;
	}
	memcpy(out, game, kGameRows * sizeof *game);
	DlcRow* row = out + kGameRows;
	for (const Pack& p : kPacks)
		for (uint32_t k = 0; k < kPackColours; ++k) *row++ = {p.item, p.firstColour + k, p.offer, game[0].title};
	return true;
}

int FillSwatches(float (*rgba)[4], int32_t* kind, float (*extra3)[3]) {
	int written = 0;
	for (const Swatch& s : kSwatches) {
		float* colour = rgba[s.index];
		if (colour[0] || colour[1] || colour[2] || colour[3] || kind[s.index] != kPlain) continue;
		memcpy(colour, s.rgba, sizeof s.rgba);
		kind[s.index] = s.shaded ? kShadedExtra3 : kPlain;
		if (s.shaded) memcpy(extra3[s.index], kShadedExtra, sizeof kShadedExtra);
		++written;
	}
	return written;
}

TablePatch PatchTable(const TableSites& sites, uint32_t gameTable, uint32_t table) {
	if (*sites.bound != kGameBound) return TablePatch::Unknown;
	for (uint32_t field = 0; field < 4; ++field) {
		uint32_t imm;
		memcpy(&imm, sites.refs[field], sizeof imm);
		if (imm != gameTable + 4 * field) return TablePatch::Unknown;
	}
	uint32_t written = 0;
	for (; written < 4; ++written) {
		BYTE from[4], to[4];
		const uint32_t game = gameTable + 4 * written, own = table + 4 * written;
		memcpy(from, &game, 4);
		memcpy(to, &own, 4);
		if (!PatchCode(sites.refs[written], from, to)) break;
	}
	const BYTE stockBound[1] = {kGameBound}, bound[1] = {kBound};
	if (written == 4 && PatchCode(sites.bound, stockBound, bound)) return TablePatch::Patched;
	// Put back what was written: with the bound still 40 the fill reads the game's rows wherever the refs point, but
	// the game's own table is the one its other code knows.
	while (written--) {
		BYTE from[4], to[4];
		const uint32_t game = gameTable + 4 * written, own = table + 4 * written;
		memcpy(from, &own, 4);
		memcpy(to, &game, 4);
		PatchCode(sites.refs[written], from, to);
	}
	return TablePatch::PatchFailed;
}

namespace {

// Ember's table: lives as long as the process, as the game's static table does.
DlcRow g_table[kRows];

using PaletteFn = int(__cdecl*)(int32_t* count, float (*rgba)[4], int32_t* kind, float (*extra4)[4], float (*extra3)[3]);
PaletteFn g_palette;

int __cdecl PaletteHook(int32_t* count, float (*rgba)[4], int32_t* kind, float (*extra4)[4], float (*extra3)[3]) {
	const int result = g_palette(count, rgba, kind, extra4, extra3);
	if (*count < static_cast<int32_t>(kPaletteSize)) {
		Log("sidecar: console colours: the palette has %d swatches, not %zu: none added", *count, kPaletteSize);
		return result;
	}
	if (const int written = FillSwatches(rgba, kind, extra3); written != static_cast<int>(kAddedRows))
		Log("sidecar: console colours: only %d of the 16 swatches were blank, %d added", written, written);
	return result;
}

} // namespace

void Apply(const OnlineBuild& build) {
	if (!build.colourPalette) return Log("sidecar: console colours: not ported to the %s build", build.name);
	// Timing: the palette is built once by 0x801240 (called from 0x40294F) and the DLC colour map by the DLC manager's
	// construction (0x7E42A0 -> 0x622C00), both from the game's own code after its entry point. This runs in the
	// sidecar's DllMain, which comes before that entry point on both load paths: the launcher's DetourCreateProcessWithDlls
	// puts the sidecar in the import table (loaded with the exe's imports), and the drop-in xlive.dll loads it from the
	// thunk it put on the entry point before the original entry runs. So both patches are in before either is built.
	auto* entry = reinterpret_cast<uint8_t*>(Rebase(build.colourPalette));
	if (memcmp(entry, kPaletteEntry, sizeof kPaletteEntry))
		return Log("sidecar: console colours: the palette builder holds other bytes: none added");
	const auto gameTable = static_cast<uint32_t>(Rebase(build.colourTable));
	if (!BuildTable(reinterpret_cast<const DlcRow*>(gameTable), g_table))
		return Log("sidecar: console colours: the game's colour table differs from the Community one: none added");
	// The hook first: if it cannot go in, the table is left alone (offered swatches would be blank).
	g_palette = reinterpret_cast<PaletteFn>(entry);
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	DetourAttach(reinterpret_cast<PVOID*>(&g_palette), reinterpret_cast<PVOID>(PaletteHook));
	if (const LONG error = DetourTransactionCommit())
		return Log("sidecar: console colours: the palette hook failed (%ld): none added", error);
	const TableSites sites{reinterpret_cast<uint8_t*>(Rebase(build.colourTableBound)),
		{reinterpret_cast<uint8_t*>(Rebase(build.colourItemRef)), reinterpret_cast<uint8_t*>(Rebase(build.colourIdRef)),
		 reinterpret_cast<uint8_t*>(Rebase(build.colourOfferRef)), reinterpret_cast<uint8_t*>(Rebase(build.colourTitleRef))}};
	const TablePatch patch = PatchTable(sites, gameTable, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_table)));
	if (patch == TablePatch::Patched) return Log("sidecar: console colours: added %zu (table %zu rows)", kAddedRows, kRows);
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	DetourDetach(reinterpret_cast<PVOID*>(&g_palette), reinterpret_cast<PVOID>(PaletteHook));
	const LONG error = DetourTransactionCommit();
	Log("sidecar: console colours: the table's code %s: none added%s",
	    patch == TablePatch::Unknown ? "holds other bytes" : "could not be made writable",
	    error ? " (the palette hook could not be taken out)" : "");
}

} // namespace sfxt::colours
