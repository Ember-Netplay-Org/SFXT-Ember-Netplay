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
// Costumes are counted from 0 here; the game numbers them from 1 (Match.cxx
// FillRequest), which only the code that talks to the game adds. Colours are a
// fighter's look (SfxtLook.hxx), not the roster's.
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

// The most costumes any fighter has (const.lua's costume_num is at most 3).
constexpr int kMaxCostumes = 3;
// A stage's floors as a choice, as the game's own stage select offers them (S 0x9A8A70): all of them (no floor chosen,
// the select's default: the battle starts on floor 0 and moves to the next floor after each round won by KO that does
// not end the match, the "wall break"), or one fixed floor (the battle stays on it). Floors are counted from 0.
struct Floors {
	enum class Kind { All, Fixed };
	Kind kind = Kind::All;
	int fixed = 0; // Kind::Fixed: the floor

	static constexpr Floors AllFloors() { return {}; }
	static constexpr Floors Fixed(int floor) { return {Kind::Fixed, floor}; }
	// The floor the battle starts on, and whether it moves on after a KO round (the Setting's floor and gate words).
	constexpr int StartingFloor() const { return kind == Kind::Fixed ? fixed : 0; }
	constexpr bool Change() const { return kind == Kind::All; }
	constexpr bool operator==(const Floors&) const = default;
};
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
// The stage choice for a stage and a floor choice of it, or -1 (a fixed floor the stage does not have, or any fixed floor
// of a one-floor stage).
std::int64_t StageChoice(int stage, Floors floors);
// The stage and floor choice a choice names, if Versus offers it.
std::optional<StageFloor> VersusStageOf(std::int64_t choice);

// The sha256 of the const.lua the roster was generated from, and the fingerprint
// a room's build id carries ("sfxt-picks/" and its first sixteen hex digits).
const char* SourceSha256();
const char* Fingerprint();

} // namespace sfxte::roster
