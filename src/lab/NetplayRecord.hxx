#pragma once

// SFXT_LAB_FRAMES (and SFXT_LAB_FRAME_DUMPS) for a room's netplay match (lab builds; docs/guides/DEV_SWITCHES.md): the
// lab's reference record (lab/FrameRecord) of every frame's first save the session makes, in `frames-<n>.txt` of the
// data folder, n counting the process's sessions. Two copies' records align with tools/refdiff.py: where no rollback
// happened (a delay-2 run on a quiet link) a frame's first save is its confirmed state, so the first differing part of a
// differing checkpoint is named, with both copies' bytes from the dumps. Declared apart from FrameRecord.hxx so the sidecar
// sees none of the core's headers.

#include <filesystem>
#include <string>

#include "netplay/NetplayLog.hxx"

namespace sfxt::battle {
class GameBattle;
class SaveWatch;
} // namespace sfxt::battle

namespace sfxt::lab {

// The process's watch for `game`'s netplay saves, or null: SFXT_LAB_FRAMES unset or 0, or not understood (the reason in
// *why).
battle::SaveWatch* NetplayRecordFromSwitches(battle::GameBattle& game, std::filesystem::path dataDir, netplay::LogSink log,
                                             std::string* why);

} // namespace sfxt::lab
