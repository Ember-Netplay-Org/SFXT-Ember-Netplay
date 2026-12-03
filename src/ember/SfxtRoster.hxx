#pragma once

// SFxT's roster and stages: which fighters and stages exist and how many
// costumes each fighter has, as the game's const.lua lists them
// (tools/roster/extract_roster.py turns it into SfxtRosterData.inc and
// data/pick-space.json). A fighter's id is its position in const.lua's `charas`
// table and a stage's id its position in `fields`; the data fingerprint (the
// sha256 of that const.lua) says which game data the ids are of, so a room
// built on another const.lua is refused rather than misread. Every copy of the
// same game data has the same roster. docs/design/EMBER_PICKS.md has the
// evidence for each rule and what is not verified.
//
// Costumes and colours are counted from 0 here; the game numbers them from 1
// (Match.cxx FillRequest), which only the code that talks to the game adds: a costume as +1, a colour as ColourFileOf + 1.
//
// No game code and no library: the room host builds it on Linux with g++ alone.

#include <cstdint>
#include <optional>

namespace sfxte::roster {

struct Fighter {
	const char* code; // the game's three characters, as its battle request names a fighter
	const char* name; // English
	int costumes;
	bool guest; // a PS3/Vita guest the PC exe hides; the Complete PC Fix's data carries it
};

enum class StageKind { Training, Normal, MidBoss, FinalBoss };

struct Stage {
	const char* code; // as the battle request names a stage
	const char* name;
	int floors;
	StageKind kind;
	bool versus; // Versus offers it (everything but the Training stage; not verified)
};

// Colours a pick offers: 59, the same for every fighter and costume. Index 0 is the costume's own colours (the game's
// colour file 1). Index 1 to 58 is the game's custom colour (colour file 2) painted with one palette colour on every
// cluster of the costume (skin, hair, cloth, ...): the colour ids 2 to 59 of the palette (the two free colours, the
// DLC colour table's ids 4 to 59 with the 16 ConsoleColours adds). The request's customisation block holds one
// palette id per cluster; without it every file but the first is drawn all white (docs/design/EMBER_PICKS.md).
constexpr int kColours = 59;
// The palette id a pick colour paints, 0 for the costume's own colours: index 1 is id 2, index 58 is id 59.
constexpr int PaintOf(int colour)
{
	return colour == 0 ? 0 : colour + 1;
}
// The game's colour file of a pick colour, counted from 0 as the launch does: 0 (the costume's own) or 1 (custom).
constexpr int ColourFileOf(int colour)
{
	return colour == 0 ? 0 : 1;
}
// The most costumes any fighter has (const.lua's costume_num is at most 3).
constexpr int kMaxCostumes = 3;
// A stage choice is `stage * kFloorSlots + floor`; floors are counted from 0.
constexpr int kFloorSlots = 4;

int FighterCount();
int StageCount();

// Null for an id the game does not have.
const Fighter* FighterAt(int id);
const Stage* StageAt(int id);
// -1 for a code the game does not have.
int FighterIdOf(const char* code);
int StageIdOf(const char* code);

struct StageFloor {
	int stage;
	int floor;
};
// The stage choice for a stage and floor of it, or -1.
std::int64_t StageChoice(int stage, int floor);
// The stage and floor a choice names, if Versus offers it.
std::optional<StageFloor> VersusStageOf(std::int64_t choice);

// The sha256 of the const.lua the roster was generated from, and the fingerprint
// a room's build id carries ("sfxt-picks/" and its first sixteen hex digits).
const char* SourceSha256();
const char* Fingerprint();

} // namespace sfxte::roster
