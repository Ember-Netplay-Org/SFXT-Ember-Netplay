#pragma once

// SFXT_LAB_FRAMES (and SFXT_LAB_FRAME_DUMPS) for a room's netplay match (lab builds; docs/guides/DEV_SWITCHES.md): the
// lab's reference record (lab/FrameRecord) of every frame's first save the session makes, in `frames-<n>.txt` of the
// data folder, n counting the process's sessions. Two copies' records align with tools/refdiff.py: where no rollback
// happened (a delay-2 run on a quiet link) a frame's first save is its confirmed state, so the first differing part of a
// differing checkpoint is named, with both copies' bytes from the dumps. Declared apart from FrameRecord.hxx so the sidecar
// sees none of the core's headers.

#include <filesystem>
#include <memory>
#include <utility>
#include <vector>

#include "netplay/NetplayLog.hxx"

namespace sfxt::battle {
class GameBattle;
class SaveWatch;
} // namespace sfxt::battle

namespace sfxt::lab {

// A watch recording `game`'s netplay saves at `detail` (DevSwitches::frameRecord), or null when it is 0; NetplayLab owns it.
std::unique_ptr<battle::SaveWatch> MakeNetplayRecord(battle::GameBattle& game, int detail, std::vector<std::pair<int, int>> dumps,
                                                     std::filesystem::path dataDir, netplay::LogSink log);

} // namespace sfxt::lab
