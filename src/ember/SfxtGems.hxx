#pragma once

// SFxT's gems as Ember carries them: the game's gem table, Capcom's two preset units per fighter, the game's own rules
// for a unit, the room's gem rule, and the codec that puts two units into a seat's payload (docs/design/EMBER_GEMS.md).
//
// The game's battle takes five gem slots per fighter (chara info +0x50, game/RequestFill.hxx `Gems`): gem ids, 0xFFFF
// for an empty slot. A player chooses one unit per fighter of the team (`Choice`):
//
//   choice       what the fighter carries                                   where the ids come from
//   None         no gems                                                    -
//   Standard 1-5 one of the five tournament sets (v2013's default units:     kStandardSets (this file's data)
//                Attack, Defense, Cross Gauge, Pandora, Balance), the same
//                for every fighter: what tournaments play
//   Preset 1     Capcom's first preset unit for that fighter ("Sample 1")   the exe's preset table (kSampleUnits)
//   Preset 2     its second ("Sample 2")                                    the exe's preset table
//   Own 1-5      one of the five sets the player built for that fighter     Ember's pick store (SfxtPickStore.hxx);
//                in Ember's gem editor                                      "Copy sets from game save" fills empty ones
//
// The choice rides in the pick (SfxtPick.hxx) and the ids in the seat's payload, so every machine launches the same ids
// and a room can check them without the player's save. A room's table carries the gem rule (`Rule`): Standard (the
// default: the tournament sets alone, as Evo 2013 played), Casual (any set: Capcom's presets and the player's own too),
// or Off.
//
// The data is the exe's (tools/gems/extract_gems.py writes SfxtGemData.inc from the community SFTK.exe): numbers and
// the keys of the game's own text, which the game folder supplies at run time (SfxtGemText.hxx). No game text is copied.
//
// Only the C++ standard library: the room host builds it on Linux with g++ alone. No state.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace sfxte::gems {

enum class GemKind : std::uint8_t { Assist = 0, Boost = 1 };
constexpr std::uint16_t kNoGem = 0xFFFF;

// One effect of a gem: the game's effect type and magnitude (tenths of a percent for a boost's rates), and the key of
// its line of text with how the game shows the number. Type -1: no effect.
struct GemEffect {
	std::int16_t type;
	std::int16_t magnitude;
	const char* textKey;
	int display;
};
// What sets a gem off: the game's condition kind, how many times (or seconds, or percent), and the key of its text.
struct GemCondition {
	int kind;
	int count;
	const char* textKey;
};
// An assist gem's cost while equipped (a lower rate, or Cross Gauge used when it acts) and its text.
struct GemPenalty {
	int kind;
	int amount;
	const char* textKey;
	int display;
};
// One gem of the game's table (the exe's parameter record joined with its text record).
struct GemRecord {
	std::uint16_t id;
	GemKind kind;
	int category; // boost: 0 attack, 1 defense, 2 speed, 3 vitality, 4 Cross Gauge; assist: the game's assist families
	int slots;    // slot cost in a unit
	int durationFrames;
	std::array<GemEffect, 3> effects;
	GemCondition condition;
	GemPenalty penalty;
	const char* nameKey; // empty for Challenge mode's gems (InGemMenu)
	int flag;
	int level;
	int number; // the number the game's lists show
};
// A fighter's two preset units (three slots each; kNoGem empty), by the game's three-letter code.
struct SampleUnits {
	const char* code;
	std::array<std::array<std::uint16_t, 3>, 2> units;
};

// Every gem the game has, in id order; null for an id it does not have.
std::span<const GemRecord> All();
const GemRecord* Find(std::uint16_t id);
// Whether the game's Gem Customize offers the gem: every gem its text table names. The 37 it leaves unnamed (ids 306 to
// 344 but 309 and 310; every gem that lasts 99 seconds is among them) are Challenge mode's: their one name is a family
// name ("Iron Wall", gem.m4s ID_GMC_NAM_0300 to 0309) that only the mission, trial and tutorial windows
// (dan_window.m4s) use.
bool InGemMenu(const GemRecord& gem);
// The sha256 of the SFTK.exe the data came from.
const char* SourceSha256();

// A unit: the five slots, gems first and empty slots last. The battle reads five; the game's units hold three gems (its
// Gem Customize screen's three places, the presets' three ids), so a unit's last two slots are always empty (Check).
constexpr int kUnitSlots = 5;
constexpr int kUnitGems = 3;
using Unit = std::array<std::uint16_t, kUnitSlots>;
constexpr Unit kEmptyUnit{kNoGem, kNoGem, kNoGem, kNoGem, kNoGem};
// A team's units: [0] the point's, [1] the partner's.
using TeamUnits = std::array<Unit, 2>;
constexpr TeamUnits kNoUnits{kEmptyUnit, kEmptyUnit};

// The most slots a unit's gems may cost together. The game's own limit is a title-storage setting it no longer
// downloads; this is the structural bound of five slots, and docs/design/EMBER_GEMS.md has what is verified.
constexpr int kMaxUnitCost = kUnitSlots;
// The slots the unit's gems cost together (an id the table lacks costs none).
int CostOf(const Unit& unit);
// The game's own rules for a unit (its editor's refusals, message box ID_DLG_GAM_1206/1207/1209, and its three places).
enum class UnitProblem { None, NotPacked, TooManyGems, UnknownGem, OverCost, SameGemThrice, AssistFamilyThrice };
UnitProblem Check(const Unit& unit);
// The unit's gems first, in their order, then the empty slots.
Unit Packed(const Unit& unit);

// A fighter's unit choice, as the pick carries it (four bits per fighter).
enum class Choice : std::uint8_t {
	None = 0,
	Standard1, Standard2, Standard3, Standard4, Standard5,
	Preset1, Preset2,
	Own1, Own2, Own3, Own4, Own5,
};
constexpr int kChoices = 13;
constexpr int kStandardSlots = 5;
constexpr int kPresets = 2;
constexpr int kOwnSets = 5;
static_assert(kChoices == 1 + kStandardSlots + kPresets + kOwnSets && kChoices <= 16, "a choice fits four bits");
// What a fighter of the player's own pick carries until they choose: the Attack tournament set (Standard 1), which
// every table but Off allows. No gems by default left players forgetting theirs (players asked for it, 2026-12-09).
// The player's pick store gives it (SfxtPickStore: the first team, a fighter newly picked); the pick codec's own
// fighter carries None, so a team the codec repairs never names gems its seat's payload lacks.
constexpr Choice kDefaultChoice = Choice::Standard1;
constexpr bool ValidChoice(int choice) { return choice >= 0 && choice < kChoices; }
// The standard set (0..4), preset (0, 1) or own set (0..4) a choice names.
std::optional<int> StandardOf(Choice choice);
std::optional<int> PresetOf(Choice choice);
std::optional<int> OwnOf(Choice choice);
constexpr Choice StandardChoice(int set) { return static_cast<Choice>(static_cast<int>(Choice::Standard1) + set); }
constexpr Choice PresetChoice(int preset) { return static_cast<Choice>(static_cast<int>(Choice::Preset1) + preset); }
constexpr Choice OwnChoice(int set) { return static_cast<Choice>(static_cast<int>(Choice::Own1) + set); }

// The tournament sets (kStandardSlots of them), each the same for every fighter.
std::span<const Unit> StandardSets();
// The fighter's preset `preset` (0 or 1) as a unit; none for a fighter the game has no presets for (the console guests).
std::optional<Unit> PresetUnit(const char* code, int preset);
// The unit a standard set or preset choice gives the fighter `code`; none for any other choice, or one that names
// nothing for that fighter.
std::optional<Unit> FixedUnit(Choice choice, const char* code);

// The ids a choice gives a fighter, and the unit it is given: None, no gems; a standard set or a preset, exactly that
// unit (FixedUnit); an own set, any unit the game's rules allow (Check).
bool Fits(Choice choice, const Unit& unit, const char* code);

// A table's gem rule (room::Rules::gameRule for SFxT). Standard is the default: its number is 0.
enum class Rule : std::uint8_t { Standard = 0, Casual = 1, Off = 2 };
constexpr int kRules = 3;
constexpr bool ValidRule(int rule) { return rule >= 0 && rule < kRules; }
// Whether the table's rule lets a fighter carry what the choice names.
bool Allows(Rule rule, Choice choice);
// The choice a table's rule turns `choice` into: itself where allowed, else None.
Choice Allowed(Rule rule, Choice choice);

// The two units as a seat's payload carries them, in a block of twelve bytes: ten slots of nine bits each (0 for an empty
// slot, else the gem's place in All() + 1, so bytes of zeros carry no gems), least significant bit first, the point's
// five slots then the partner's. The slots use the block's first 90 bits; the last six are the block's spare field,
// which the block's user gives a meaning (SfxtPick: the two voices), bit 0 of `spare` in the block's bit 90.
constexpr std::size_t kPackedBytes = 12;
constexpr std::size_t kSpareBits = 8 * kPackedBytes - 2 * kUnitSlots * 9; // 6
struct UnitBlock {
	TeamUnits units = kNoUnits;
	std::uint8_t spare = 0; // kSpareBits bits
	friend bool operator==(const UnitBlock&, const UnitBlock&) = default;
};
using PackedBlock = std::array<std::uint8_t, kPackedBytes>;
PackedBlock Pack(const UnitBlock& block);
// The block packed bytes hold; none for bytes Pack could not have written (a slot naming a place past the table).
std::optional<UnitBlock> Unpack(std::span<const std::uint8_t> bytes);

} // namespace sfxte::gems
