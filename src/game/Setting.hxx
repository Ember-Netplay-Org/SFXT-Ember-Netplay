#pragma once

// The Setting (Battle::Request +4, 0x194 bytes), the one owner of its layout: the offsets Ember's launches write and
// read, for Versus (VersusLaunch), Training (TrainingMode) and both (RequestFill). Includes: the C++ library alone.

#include <cstddef>

namespace sfxt::game::setting {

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
// The same +0x104 block in a Training mode's Setting is Training's options, four words each ({value, default, min, max},
// the pause menu's table): option 0 is the dummy's action (TrainingMode's DummyAction).
constexpr std::size_t kTrainingOptions = kScreenDefaults, kTrainingOptionBytes = 16;
constexpr std::size_t kDummyAction = kTrainingOptions;

} // namespace sfxt::game::setting
