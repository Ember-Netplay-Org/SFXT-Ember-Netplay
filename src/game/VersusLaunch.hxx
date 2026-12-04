#pragma once

// A Versus battle built from data, with no select screen (docs/design/EMBER_VERSUS_RE.md Q1 and Q2,
// docs/design/EMBER_MATCH_FLOW.md). One launch is armed at a time; the next Versus the main menu starts is that battle:
//   - VersusMode's first step ("VersusMode Launch Init") takes the stage select's Next row instead (MenuFlow's flow
//     redirect): straight to the VS screen, as the title demo goes;
//   - VersusEvent::Created builds the Request the select screens would have: the game's own create-request runs with
//     the machine's inputs it reads replaced (the device-per-slot list answers {0, 0, 1, 1} and the team mode option
//     reads 0, so there are exactly two player records, one per side), then the four fighters, the stage, its BGM and
//     every field of the Setting that came from this machine are written from the launch or to a fixed value (the
//     table in VersusLaunch.cxx), and the VS screen gets its character list;
//   - VersusEvent::Started writes those fields once more, checks the two player records, logs the Setting ("setting:"
//     lines, which two machines' logs diff byte for byte outside their pointer words) and hands the battle to MenuFlow.
// The launch is taken by that battle. Game thread. Includes: the C++ library alone.

#include "BattleAddresses.hxx"
#include "HookSet.hxx"
#include "PaletteIds.hxx"

#include <array>

#include "Floors.hxx"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace sfxt::game {

// A fighter as the game names it: its three letters (const.lua `charas`), its costume and colour counted from 0 as
// Ember's pick counts them (the game counts both from 1: EMBER_PICKS.md). `colour` is the game's colour file
// (<CODE>_<costume>_<colour>.obj.emm) from 0: the material the fighter is drawn with. `palette` is the request's
// customisation block (chara info +0x28): one palette id per colour cluster of the costume (skin, hair, cloth, ...), as
// the game's own select copies a save slot's ten ids into it (PaletteIds.hxx).
// A fighter's five gem slots (chara info +0x50): gem ids of the game's gem table (boost 1..~344, assist 500..562;
// S 0xF3B500), 0xFFFF for an empty slot. Rooms launch with none; the lab's developer launch may equip some.
using Gems = std::array<std::uint16_t, 5>;
constexpr Gems kNoGems{0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF};
struct LaunchFighter {
	std::array<char, 4> code{}; // "RYU" and its end
	int costume = 0;
	int colour = 0;
	Palette palette{};
	Gems gems = kNoGems;
};
struct LaunchTeam {
	LaunchFighter point, partner;
};
// The battle's music: the stage's own (the stage BGM table, no random). The only rule SFxT Ember has.
enum class BgmRule { StageTheme };

struct BattleLaunch {
	std::array<LaunchTeam, 2> teams; // [0] side 1 (P1), [1] side 2 (P2)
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
constexpr const char* kVersusSettingFormat = "versus-setting/3";

// What create-request reads from this machine, as a launch hands it over (EMBER_VERSUS_RE Q1, C 0x9A4A80): the device of
// each of the four slots (side 1's two, side 2's two; two different devices on one side make two players there), and
// the Versus team mode option's index (+0x40 of the options: index 1 is two players on each side).
constexpr std::array<int, 4> kLaunchDeviceSlots = {0, 0, 1, 1};
constexpr int kLaunchTeamModeIndex = 0;
constexpr int kLaunchPlayers = 2;

// The Setting (Battle::Request +4, 0x194 bytes) as the Versus Request lays it out: the offsets the launch writes.
namespace setting {
constexpr std::size_t kSize = 0x194;
constexpr std::size_t kTeams = 0x74, kTeamRecord = 0x304;     // vector: one record per side
constexpr std::size_t kPlayers = 0x84, kPlayerRecord = 96;    // vector: one record per player
constexpr std::size_t kCharas = 0x94, kCharaRecord = 0xB0;    // vector: four chara infos
constexpr std::size_t kStage = 0xA4, kBgm = 0xB4, kScreenDefaults = 0x104, kScreenDefaultsSize = 128;
// The screen adjust (ScreenSettings +0x04/+0x08, less/more 100 on a window that is not wide): this machine's own, not
// forced. Its one reader is the HUD's cockpit (S 0x84B800), which places its top and bottom bars with it; nothing in
// the simulation reads it (2026-12-04, the Steam corpus), so each machine keeps its own window's and no comparison of
// two machines' Settings includes it.
constexpr std::size_t kOwnScreen = 0xC0, kOwnScreenSize = 8;
constexpr bool IsOwnScreen(std::size_t offset) { return offset >= kOwnScreen && offset < kOwnScreen + kOwnScreenSize; }
// The plain ranges two machines' Settings must hold alike (DescribeSetting's lines, one per range, named by offset):
// everything up to the vectors, the stage group, the screen group around the own screen adjust, the +0x104 table.
struct Range {
	std::size_t offset, size;
};
constexpr Range kComparedRanges[] = {
	{0x00, 0x74}, {kStage, 0x14}, {0xB8, kOwnScreen - 0xB8}, {kOwnScreen + kOwnScreenSize, 0xD4 - (kOwnScreen + kOwnScreenSize)},
	{kScreenDefaults, kScreenDefaultsSize}};
} // namespace setting

// The Setting's stage group (+0xA4, four words) for the stage descriptor the game's lookup gave: {descriptor, the
// starting floor, 0, the floor-change gate}, as the game's own Versus stage select builds it (S 0x9A8A70: {stage, 0, 0, 1},
// then a chosen floor writes the floor and clears the gate).
std::array<std::uint32_t, 4> StageGroup(std::uint32_t descriptor, const BattleLaunch& launch);

// Writes every field of a Setting the launch forces (the table in VersusLaunch.cxx) into `data`, a Setting with its
// three vectors as the game's create-request built it: rules, seed, the screen group, the +0x104 block (`defaults`:
// the game's own table), the per-machine heap words of the side records and chara infos, gems off, voice 0, and every
// player human with the device of its index. The fighters, stage and BGM are the game's own writers' (Fill).
void ForceSetting(std::uint8_t* data, const BattleLaunch& launch, std::span<const std::uint8_t, setting::kScreenDefaultsSize> defaults);
// The Setting's player records.
int PlayerRecords(const std::uint8_t* data);
// The Setting as "setting:" lines without the prefix ("+0x00 <hex>", ... then "v74", "v84", "v94": each vector's
// elements), for two machines' logs to diff (laptop-setup/linux/sfxt-setting-diff.py).
std::vector<std::string> DescribeSetting(const std::uint8_t* data);

// The hooks into `hooks` for the exe at `image`, and the select-screen skip into MenuFlow's flow redirects (call before
// MenuFlow's hooks are committed). Every function a launch calls is checked against its prologue here: a mismatch
// leaves launches refused (NotInstalled). Launches can be armed once `hooks` has committed. Once per process.
void InstallVersusLaunch(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());
// Launches can be armed (every called function in place, the hooks committed).
bool VersusLaunchAvailable();

// Arms the next Versus. Game thread.
std::optional<LaunchRefusal> ArmLaunch(const BattleLaunch& launch);
// Drops an armed launch that has not started its battle.
void DisarmLaunch();
bool LaunchArmed();
// True once per launched battle, on the first call after VersusEvent::Started took the launch (the sidecar's per-battle
// reset and its developer pair's session).
bool TakeLaunchedBattle();
// The launch the running (or last) launched battle was built from; null before one.
const BattleLaunch* LaunchedBattle();

} // namespace sfxt::game
