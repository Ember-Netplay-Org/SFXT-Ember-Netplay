#pragma once

// The Setting (Battle::Request +4, 0x194 bytes), the one owner of its layout: the offsets Ember's launches write and
// read, for Versus (VersusLaunch), Training (TrainingMode) and both (RequestFill). Includes: the C++ library alone.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace sfxt::game::setting {

constexpr std::size_t kSize = 0x194;
constexpr std::size_t kReplayMode = 0x3C, kReplayAnalysis = 0x40, kReplayStart = 0x44;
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
// One of the Setting's vectors (its begin and end pointers at `vector`), `size` bytes a record: the first record and how
// many there are (none for an empty or broken vector).
struct Records {
	std::uint8_t* first = nullptr;
	int count = 0;
};
inline Records RecordsAt(const std::uint8_t* setting, std::size_t vector, std::size_t size) {
	std::uint8_t* begin = nullptr;
	std::uint8_t* end = nullptr;
	std::memcpy(&begin, setting + vector, sizeof begin);
	std::memcpy(&end, setting + vector + 4, sizeof end);
	if (!begin || end < begin) return {};
	return {begin, static_cast<int>(static_cast<std::size_t>(end - begin) / size)};
}

// A player record's control (the battle's readers re-read it each frame: S 0x828520's readPads, the AI's "is this chara
// the CPU's", S 0x855090): its kind and the pad device it reads (-1 none). Kind 0 plays its pad slot's word, 2 is the CPU,
// 3 Training's standing dummy (its stance and guard from Training's options, S 0x8DA8B0). A chara record's player record
// (+0xA8, S 0x480110) is the director pad slot the chara plays.
constexpr std::size_t kPlayerKind = 0x1C, kPlayerDevice = 0x20, kCharaPlayer = 0xA8;
constexpr int kKindPad = 0, kKindCpu = 2, kKindTrainingDummy = 3;
// The same +0x104 block in a Training mode's Setting is Training's options, four words each ({value, default, min, max},
// the pause menu's table): option 0 is the dummy's action (TrainingMode's DummyAction).
constexpr std::size_t kTrainingOptions = kScreenDefaults, kTrainingOptionBytes = 16;
constexpr std::size_t kDummyAction = kTrainingOptions;

} // namespace sfxt::game::setting
