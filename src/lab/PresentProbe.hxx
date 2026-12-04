#pragma once

// SFXT_PRESENT_PROBE=1 (lab builds; docs/guides/DEV_SWITCHES.md): what the player of a room's netplay match SEES across a
// rollback, measured where the frame is presented (Kate 12-03: "a very sudden restore of a few frames" at delay 0, with
// every rollback one frame deep and an even cadence). A save watch around the session's saves (it passes every call on to
// the lab's frame record when that runs too) plus a look at every presented frame:
//
//   - the frame shown: the newest frame whose state the battle holds when the frame is presented. It must never go back
//     ("present: the shown frame went back"), a frame must never be presented between a rollback's load and the end of
//     its replay ("present: shown mid-replay"), and the state's own clock (the spawn clock, which a load puts back) must be
//     the one the shown frame saved ("present: the state's clock ...");
//   - one line per rollback, at the first presented frame after it:
//       rollback: present P: shown S -> loaded L, replayed R to T, shown after A; correction at frame T (shown or not): <parts>
//     T is the newest frame played when the rollback came: GGPO rolls back inside the call that has just played and saved
//     the next frame, so T's predicted first play is usually NEVER shown (T = S + 1) and the player sees S (predicted)
//     followed by the corrected T. The correction compares T's first play (what the eye expected next) with T after the
//     replay (what is shown): each fighter's position (actor +0x60) and its memento outside the pose (largest float change
//     and where), the pose's largest change, the view director's memento (the camera), the time director's (the
//     timer), the live Eva effects (sparks, trails: the one presentation state a load can put back that the replay does
//     not reproduce, lab ReplayAudit) and the orphaned ones now;
//   - the battle's line: presents, rollbacks and their depths (T - L), every violation counted, the corrections by kind;
//   - the Eva effect pool every 15 s and per battle ("present: effects"): live now, peak, mean, saves at 250+ of 256 (a
//     full pool refuses new sparks), the rollbacks of the window.
//
// Presented() hands the composition root the present's number and the frame shown for the developer's frame stream
// (src/sfxt/DevGrab), so grabbed frames line up with these lines. The probe keeps the timeline; the looks and their
// corrections are lab/PresentLook, the pool windows lab/EffectPoolWindows, the camera dump lab/ViewDump. Game thread only.

#include <filesystem>
#include <memory>
#include <string>

#include "netplay/NetplayLog.hxx"
#include "sfxt/DevGrab.hxx"

namespace sfxt::battle {
class GameBattle;
class SaveWatch;
} // namespace sfxt::battle

namespace sfxt::lab {

// The probe around `inner` (the lab's frame record, or null) at `level` 1 or 2 (DevSwitches::presentProbe), or null at 0;
// NetplayLab owns it. With 2 each present also appends the view director (the camera) to <dataDir>/view-<session>.bin, records
// {shown frame, present, memento bytes m, object bytes o; the memento as the shown frame's save recorded it, the object's
// first o (<= 0x800) readable bytes}: two copies' camera state per frame, for tools/view-diff.py.
std::unique_ptr<battle::SaveWatch> MakePresentProbe(battle::GameBattle& game, battle::SaveWatch* inner, int level,
                                                    std::filesystem::path dataDir, netplay::LogSink log);

// The in-game lab's battle frame the next presents show (lab/SyncTestLab; -1 outside its battles): the tag of a present
// no netplay probe watches.
void NoteLabFrame(int frame);

// One presented frame (every one, from the Present hook): the checks above, and what the frame showed for the grab's
// stream (src/sfxt/DevGrab). Without the probe, the present's number alone.
devgrab::FrameTag Presented();

} // namespace sfxt::lab
