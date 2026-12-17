#pragma once

// A Versus battle built from data, with no select screen (docs/design/EMBER_VERSUS_RE.md Q1 and Q2,
// docs/design/EMBER_MATCH_FLOW.md). One launch is armed at a time; the next Versus the main menu starts is that battle:
//   - VersusMode's first step ("VersusMode Launch Init") takes the stage select's Next row instead (MenuFlow's flow
//     redirect): straight to the VS screen, as the title demo goes;
//   - VersusEvent::Created builds the Request the select screens would have: the game's own create-request runs with
//     the machine's inputs it reads replaced by the launch's shape (ShapeOf: Singles reads the device list
//     {0, 0, 1, 1} and team mode 0, so two player records, one per side; two humans a side {0, 1, 2, 3}, so four, with
//     team mode 1 for Scramble and 0 for Tag), then the four fighters, the stage, its BGM and every field of the Setting that came from this machine
//     are written from the launch or to a fixed value (the table in VersusLaunch.cxx), and the VS screen gets its
//     character list;
//   - VersusEvent::Started writes those fields once more, checks the player records' count, logs the Setting ("setting:"
//     lines, which two machines' logs diff byte for byte outside their pointer words) and hands the battle to MenuFlow.
// The launch is taken by that battle. Game thread. Includes: the C++ library alone.

#include "BattleAddresses.hxx"
#include "HookSet.hxx"
#include "RequestFill.hxx"
#include "Setting.hxx"
#include "SidePlayers.hxx"

#include <array>

#include "Floors.hxx"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace sfxt::game {

// The battle's music: the stage's own (the stage BGM table, no random). The only rule SFxT Ember has.
enum class BgmRule { StageTheme };

// What a launch hands create-request in place of this machine's inputs (EMBER_VERSUS_RE Q1, C 0x9A4A80), and what it
// makes of them: the device of each of the four select slots (side 1's two, side 2's two: two different devices on one
// side make two players there; DuoVsSolo and CoopTraining read {0, 1, 2, 2}, three records: left's two human players
// and right's one folded team), the player records that gives, and Scramble: both the Versus team mode option's index
// (+0x40 of the options, table S 0xE096F4: index 1 is Scramble, which also makes two players a side) and the Setting's
// Scramble word (+0x18, rules[6]) the battle reads, 1 putting all four fighters on screen (the PC benchmark's battle,
// S 0x7D09D0, and the online lobby's Scramble, S 0xA9EA60, set it too).
struct LaunchShape {
	fill::DeviceSlots devices;
	int players;
	int scramble;
};
constexpr LaunchShape ShapeOf(Lineup lineup) {
	const LineupSpec* spec = SpecOf(lineup);
	if (!spec) return {}; // no lineup: no players, which CheckLaunch and the battle's start refuse
	return {spec->devices, spec->nativePlayers, spec->scramble};
}

struct BattleLaunch {
	LaunchTeams teams;               // [0] side 1 (P1), [1] side 2 (P2)
	Lineup lineup = Lineup::Singles;
	std::array<char, 4> stage{};     // const.lua `fields`: "UWZ"
	// All floors (start on floor 0, the next floor after each KO round that does not end the match: Flow::Main::RoundOver
	// S 0x835CA0 asks S 0xBB4FC0, which reads the gate, Setting +0xB0) or one fixed floor (Floors.hxx).
	Floors floors = Floors::All();
	int rounds = 3;                  // 1, 3, 5 or 7: the Versus menu's round count
	int roundSeconds = 99;           // 30, 60 or 99
	std::uint32_t seed = 0;          // the fighters' seed base (Setting +0x70)
	BgmRule bgm = BgmRule::StageTheme;
};

enum class LaunchRefusal {
	NotInstalled,  // the hooks are not in, or a function the launch calls is not the expected code
	AlreadyArmed,  // a launch waits for its battle
	BadLineup,     // not a lineup the game knows
	BadRounds,     // not 1, 3, 5 or 7
	BadRoundTime,  // not 30, 60 or 99 s
	BadFighter,    // a code that is not three letters, a costume or colour below 0, a palette id above kMaxPaletteId
	BadStage,      // a stage code that is not three letters, a floor below 0
};
const char* Describe(LaunchRefusal refusal);
// Whether the launch's own data is one the game takes (the hooks aside).
std::optional<LaunchRefusal> CheckLaunch(const BattleLaunch& launch);

// The set of Setting fields a launch forces, as a version: a build id names it, so two copies that force different
// fields never meet in a room (EMBER_VERSUS_RE Q7). Bump it with any change to the table in VersusLaunch.cxx.
constexpr const char* kVersusSettingFormat = "versus-setting/6";

// Writes every field of a Setting the launch forces (the table in VersusLaunch.cxx) into `data`, a Setting with its
// three vectors as the game's create-request built it: rules, seed, the screen group, the +0x104 block (`defaults`:
// the game's own table), the per-machine heap words of the side records and chara infos, gems off, and every
// player human with the device of its index. The fighters, their voices, the stage and BGM are the game's own writers'
// (Fill), and their chara +0x18 voice stays what Fill wrote it as: never this function's.
void ForceSetting(std::uint8_t* data, const BattleLaunch& launch, std::span<const std::uint8_t, setting::kScreenDefaultsSize> defaults);
// The Setting's player records.
int PlayerRecords(const std::uint8_t* data);
// The Setting as "setting:" lines without the prefix ("+0x00 <hex>", ... then "v74", "v84", "v94": each vector's
// elements), for two machines' logs to diff (laptop-setup/linux/sfxt-setting-diff.py).
std::vector<std::string> DescribeSetting(const std::uint8_t* data);

// The hooks into `hooks` for the exe at `image`, and the select-screen skip into MenuFlow's flow redirects (call before
// MenuFlow's hooks are committed, after fill::Install). Every function a launch calls is checked against its prologue
// here: a mismatch leaves launches refused (NotInstalled). Launches can be armed once `hooks` has committed. Once per
// process.
void InstallVersusLaunch(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());
// Launches can be armed (every called function in place, the hooks committed).
bool VersusLaunchAvailable();

// The same offline scene supplies the cast for a match and a native replay.
enum class BattleUse { Match, Watch };
std::optional<LaunchRefusal> ArmLaunch(const BattleLaunch& launch, BattleUse use = BattleUse::Match);
// Drops an armed launch that has not started its battle.
void DisarmLaunch();
bool LaunchArmed();
// True once per launched battle, on the first call after VersusEvent::Started took the launch (the sidecar's per-battle
// reset and its developer pair's session).
bool TakeLaunchedBattle();
// The launch the running (or last) launched battle was built from; null before one.
const BattleLaunch* LaunchedBattle();

} // namespace sfxt::game
