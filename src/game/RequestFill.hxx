#pragma once

// The game's writers of a mode's Battle::Request, as its select screens call them, for the modes Ember enters with no
// select screen: Versus (VersusLaunch) and Training (TrainingMode). Both modes keep their Request at ModeEvent +0xD0 and
// the VS screen's character list at +0xD8 (EMBER_VERSUS_RE.md Q1; docs/design/EMBER_TRAINING.md). One owner of:
//   - the typed fighters and teams a launch names (LaunchFighter, LaunchTeam), and whether the game takes them (CheckCast);
//   - the calls that write the four fighters, the stage and its floors, the stage's BGM and the VS screen's list: after
//     its own create-request each launch takes the Request made (RequestMade), writes the cast (WriteCast), its own
//     fields, and the VS screen's list;
//   - the device-per-slot getter's detour: while a create-request runs under ForcedDevices, it answers the given list
//     instead of the player-entry screen's (which Ember never shows).
// Game thread. Includes: the C++ library alone.

#include "BattleAddresses.hxx"
#include "Floors.hxx"
#include "HookSet.hxx"
#include "PaletteIds.hxx"
#include "Voice.hxx"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace sfxt::game {

// A fighter as the game names it: its three letters (const.lua `charas`), its costume and colour counted from 0 as
// Ember's pick counts them (the game counts both from 1: EMBER_PICKS.md). `colour` is the game's colour file
// (<CODE>_<costume>_<colour>.obj.emm) from 0: the material the fighter is drawn with. `palette` is the request's
// customisation block (chara info +0x28): one palette id per colour cluster of the costume (skin, hair, cloth, ...), as
// the game's own select copies a save slot's ten ids into it (PaletteIds.hxx).
// A fighter's five gem slots (chara info +0x50): gem ids of the game's gem table (boost 1..~344, assist 500..562;
// S 0xF3B500), 0xFFFF for an empty slot. Rooms launch the seat's units (ember/SfxtGems.hxx); the lab's developer
// launch may equip some.
// `voice` is the fighter's voice (chara info +0x18, Voice.hxx): the character's own default, Japanese or English, which
// every machine of a match must name the same (the seat's payload carries each player's choice).
using Gems = std::array<std::uint16_t, 5>;
constexpr Gems kNoGems{0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF};
struct LaunchFighter {
	std::array<char, 4> code{}; // "RYU" and its end
	int costume = 0;
	int colour = 0;
	Palette palette{};
	Gems gems = kNoGems;
	Voice voice = Voice::Default;
};
struct LaunchTeam {
	LaunchFighter point, partner;
};
using LaunchTeams = std::array<LaunchTeam, 2>; // [0] side 1 (P1), [1] side 2 (P2 or the dummy)

bool ValidFighter(const LaunchFighter& fighter);
// A stage or fighter code: three letters and the end.
bool ThreeLetters(const std::array<char, 4>& code);

// Whether the game takes what a launch casts (Versus, Training): the two teams (every fighter ValidFighter) on the stage
// and its floors (three letters, a floor from 0). The answer is the launch's own refusal: its BadFighter or its BadStage.
bool ValidTeams(const LaunchTeams& teams);
bool ValidStage(const std::array<char, 4>& stage, const Floors& floors);
template <class Refusal>
std::optional<Refusal> CheckCast(const LaunchTeams& teams, const std::array<char, 4>& stage, const Floors& floors) {
	if (!ValidTeams(teams)) return Refusal::BadFighter;
	if (!ValidStage(stage, floors)) return Refusal::BadStage;
	return std::nullopt;
}

namespace fill {

// The device of each of the four slots a create-request reads (side 1's two, side 2's two; -1 none).
using DeviceSlots = std::array<int, 4>;

// The Request's data groups, written between a Begin and a Commit: 0 rules, 4 characters, 5 stage, 6 BGM, 7 screen.
enum Group : int { kRules = 0, kCharas = 4, kStage = 5, kBgm = 6, kScreen = 7 };

// Chara info as the Request's chara group takes it (0x100 bytes on the stack, 0xB0 used).
constexpr std::size_t kCharaInfo = 0x100;
using CharaInfos = std::array<std::array<std::uint8_t, kCharaInfo>, 4>;

// Resolves and checks the writers against their prologues and attaches the device-slot detour into `hooks`; each
// launch calls it, the first one installs (one HookSet per process). False (and no writer usable) when one is not the
// expected code.
bool Install(HookSet& hooks, const BattleAddresses& addresses, const void* image);
// Installed and committed.
bool Available();

// The mode's Request (ModeEvent +0xD0) and its Setting (Request +4); null before the mode made one.
void* RequestOf(void* mode);
std::uint8_t* SettingOf(void* mode);

// While alive, the device-per-slot getter answers `slots`. Not nested.
class ForcedDevices {
public:
	explicit ForcedDevices(const DeviceSlots& slots);
	~ForcedDevices();
	ForcedDevices(const ForcedDevices&) = delete;
	ForcedDevices& operator=(const ForcedDevices&) = delete;
};

void Begin(Group group, void* request);
void Commit(Group group, void* request);

// The four fighters (slot = side * 2 + member: point 0, partner 1) into the chara group, committed; `info` keeps what
// was written, for the VS screen's list.
void WriteFighters(void* request, const LaunchTeams& teams, CharaInfos& info);
// The Setting's stage group (+0xA4, four words) for the stage descriptor the game's lookup gave: {descriptor, the
// starting floor, 0, the floor-change gate}, as the game's own Versus stage select builds it (S 0x9A8A70: {stage, 0, 0,
// 1}, then a chosen floor writes the floor and clears the gate).
std::array<std::uint32_t, 4> StageGroup(std::uint32_t descriptor, const Floors& floors);
// The stage group (Setting +0xA4) and the stage's own BGM (+0xB4), each group committed.
void WriteStage(void* request, std::uint8_t* setting, const std::array<char, 4>& stage, const Floors& floors);
// The VS screen's character list (ModeEvent +0xD8), as a select screen would have preloaded it.
void WriteVersusCharas(std::uint8_t* mode, const CharaInfos& info, const LaunchTeams& teams);

// The Request a mode's create-request made, and its Setting; none when it made none (the game's own mode follows).
struct ModeRequest {
	void* request = nullptr;
	std::uint8_t* setting = nullptr;
};
std::optional<ModeRequest> RequestMade(void* mode);
// What both launches cast into a made Request, as the select screens would: the four fighters and the stage group with
// its BGM. The fighters' chara infos are the VS screen's list's (WriteVersusCharas).
CharaInfos WriteCast(const ModeRequest& made, const LaunchTeams& teams, const std::array<char, 4>& stage, const Floors& floors);

} // namespace fill

} // namespace sfxt::game
