#pragma once

#include <cstddef>
#include <cstdint>

#include "../game/PortAddresses.hxx"

// The console colour customs (COLOURS, ADDRESSES.md "COLOURS"). The PC exe's Customize palette has 64 swatches, 16 of
// them left blank (RGBA 0) where the console versions sell four more colour packs. On Community builds the sidecar
// fills those 16 with the console's colours and adds the four packs to the DLC colour table, so the menu offers them
// like the other 40 (the packs' items are licensed like every other: Ember's xlive grants every licence).
// The palette and the table are built once at boot and only drawn: no battle state, nothing a room sends (a room's
// pick carries a colour index, which the launch turns into the palette id it paints: EMBER_PICKS.md "Colours"), so
// nothing for rollback or the fingerprint.
// The rules are plain functions on arrays, so the unit tests run them; Apply patches the running game.
namespace sfxt::colours {

// One row of the game's DLC colour table: the licence item, the colour id (read as u16), the marketplace offer's low
// half and the title id (the offer's high half).
struct DlcRow {
	uint32_t item, colour, offer, title;
};
static_assert(sizeof(DlcRow) == 16, "the game's table rows are 16 bytes");
constexpr size_t kGameRows = 40, kAddedRows = 16, kRows = kGameRows + kAddedRows;
// The game's loop bound in the table fill, and the one that reads every row of Ember's table.
constexpr uint8_t kGameBound = kGameRows, kBound = kRows;
static_assert(kRows < 0x80, "the bound is a signed imm8 compare");

// The game's 40 rows, then Ember's 16: false (out untouched) when the game's rows are not what the table holds on the
// Community builds (an added colour id already in it, an id outside the palette, rows that disagree on the title).
bool BuildTable(const DlcRow* game, DlcRow (&out)[kRows]);

// The palette as the builder fills it: rgba per swatch, the kind (-1 plain; 0 and 1 the two shaded kinds, with the
// extra4 or extra3 parameters), and the extra3 parameters. Swatch i is colour id i + 2 (ids 0 and 1 are the costume's
// own colours).
constexpr size_t kPaletteSize = 64;
constexpr int32_t kPlain = -1, kShadedExtra3 = 1;
// Writes the 16 console swatches over the ones still blank (rgba all 0 and kind -1). Returns how many it wrote: 16 on
// the PC exe, fewer if something filled some already (those are left alone).
int FillSwatches(float (*rgba)[4], int32_t* kind, float (*extra3)[3]);

// The table fill's five sites: the loop bound's imm8 and the imm32s of the four fields (+0 item, +4 colour id,
// +8 offer, +0xC title), in that order.
struct TableSites {
	uint8_t* bound;
	uint8_t* refs[4];
};
enum class TablePatch {
	Patched,     // the refs point at Ember's table and the bound is 56
	Unknown,     // some site holds other bytes (another build or something patched it): nothing written
	PatchFailed, // a page could not be made writable: whatever was written is put back
};
// Points the four refs at `table` (rows of Ember's table) when they hold gameTable's fields and the bound is 40, then
// raises the bound. The bound goes last, so a failure part-way leaves the game reading its own 40 rows.
TablePatch PatchTable(const TableSites& sites, uint32_t gameTable, uint32_t table);

// The palette builder's first bytes on the Community builds (`push ebp; mov ebp, esp; mov eax, [ebp+8]`), checked
// before it is hooked.
constexpr uint8_t kPaletteEntry[] = {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08};

// DllMain, once the build is known: the table and the palette hook, with one I10 line
// (`sidecar: console colours: added 16 (table 56 rows)`, or why not).
void Apply(const game::PortAddresses::Colours& sites);

} // namespace sfxt::colours
