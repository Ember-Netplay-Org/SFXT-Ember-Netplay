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
// Custom fighters: the generated tables are the built-in roster (the patch target's
// const.lua). A game whose const.lua lists more fighters after those gets them
// too, at the ids const.lua gives them (Adopt, called once at the game's start
// with what SfxtRosterLua read; docs/design/EMBER_CUSTOM_FIGHTERS.md). The room
// host and the launcher never call it: theirs is the built-in roster.
//
// Costumes are counted from 0 here; the game numbers them from 1 (Match.cxx
// FillRequest), which only the code that talks to the game adds. Colours are a
// fighter's look (SfxtLook.hxx), not the roster's.
//
// No game code and no library: the room host builds it on Linux with g++ alone.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "game/Floors.hxx"

namespace sfxte::roster {

struct Fighter {
	const char* code; // the game's three characters, as its battle request names a fighter
	const char* name; // English
	int costumes;
	bool guest; // a PS3/Vita guest the PC exe hides; the Complete PC Fix's data carries it
	bool custom = false; // not of the built-in roster: this game's const.lua lists it after them (Adopt)
};

enum class StageKind { Training, Normal, MidBoss, FinalBoss };

struct Stage {
	const char* code; // as the battle request names a stage
	const char* name;
	int floors;
	StageKind kind;
};

// The most costumes any fighter has (const.lua's costume_num is at most 3).
constexpr int kMaxCostumes = 3;
// A stage's floors as a choice (game/Floors.hxx: all of them, the game's own default, or one fixed floor).
using Floors = sfxt::game::Floors;
// A stage choice is `stage * kFloorSlots + slot`: a fixed floor's slot is the floor, All floors the last slot (no stage
// has that many floors: SfxtRoster.cxx checks the data). A one-floor stage is only ever All floors (the game's select
// offers no floor there).
constexpr int kFloorSlots = 4;
constexpr int kAllFloorsSlot = kFloorSlots - 1;

// The game's name of costume `costume` (0..2): "Original", "Swap", "Alternate"; "?" for another number.
const char* CostumeName(int costume);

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
	Floors floors;
};
// A stage's floor choices, as its select offers them: All floors first, then each fixed floor of a stage with more than
// one (a one-floor stage offers no floor). Empty for a stage the game does not have.
std::vector<Floors> FloorChoices(int stage);
// The stage choice for a stage and one of its floor choices, or -1.
std::int64_t StageChoice(int stage, Floors floors);
// The stage and floor choice a choice names, for any stage the game has.
std::optional<StageFloor> StageFloorOf(std::int64_t choice);

// The sha256 of the const.lua the built-in roster was generated from, and the fingerprint
// a room's build id carries: "sfxt-picks/" and its first sixteen hex digits. It is the built-in roster's, with custom
// fighters too: what guards the ids after the built-in ones is the game data fingerprint, which a room's build id
// carries beside this one (GameData.cxx: the game's own const.lua and the custom fighters' files).
const char* SourceSha256();
const char* Fingerprint();

// The fighters of the built-in roster: ids below it are the same in every copy of this build.
int BuiltInFighterCount();
// The most fighters a roster has: an id travels in one byte and the library's catalog takes no more (ember::MaxFighters).
constexpr int kMaxFighters = 255;

// A fighter as a const.lua lists it (SfxtRosterLua.hxx reads them).
struct ListedFighter {
	std::string code; // three of A-Z and 0-9
	std::string name; // may be empty: the code is shown then
	int costumes = 0;
};
// Takes the fighters a game's const.lua lists after the built-in ones as custom fighters, at the ids const.lua gives
// them. The list must begin with the built-in roster (the same codes in the same
// order with the same costume counts: a fighter's id is its place in const.lua, which the game's own tables go by) and
// have a usable entry for each fighter after it; otherwise nothing changes and the answer says why. A list with nothing
// after the built-in fighters changes nothing either.
// Once, at the game's start, before anything reads the roster (the catalog and the pictures keep what they read).
struct Adopted {
	int custom = 0;     // the custom fighters taken
	std::string reason; // why none was taken; empty when the list was the built-in roster or was taken
};
Adopted Adopt(const std::vector<ListedFighter>& listed);
// The built-in roster again (the tests).
void ForgetCustom();

} // namespace sfxte::roster
