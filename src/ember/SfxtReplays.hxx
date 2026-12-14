#pragma once

// The library's Replays service for SFxT (sf4e/sf4e__GameAdapter.hxx: ember::game::Replays; docs/design/EMBER_REPLAYS.md
// section 6), which SfxtGame's adapter hands out with Capabilities::replays on. What the Replays screen gets:
//   the listing   the replays folder (ReplayFolder: <data folder>\replays), each room match this PC fought, newest first,
//                 with each side's point fighter, the room's names, the player's Keep marks and the Ended early mark;
//                 listed on a thread of its own, at most every two seconds, re-reading only files that changed
//   Watch         ReplayPlayback on the room's battle (RoomBattle::Playback), from the main menu with no room. The copy
//                 check's reason, or any other refusal, is the screen's notice. Ember's menu steps aside while it plays
//                 (Status::logOpens) and comes back on Replays once the main menu is back (Status::returns), as SF4
//                 Ember's does around the game's battle log (SfxtShell follows both counts)
//   Keep          kept.txt in the folder (the runtime calls MarkKept)
//   Show in folder, Open folder   the library's services, on ArchivePath
//   Import        a .sfxtreplay the player hands over (Product().replayFiles), copied into the folder
//   Watch with meter, Inputs and the in-battle viewer use the same recording (ReplayInputs, ReplayControls).

namespace ember::game {
class Replays;
}

namespace sf4e::NetplayFacade { struct RuntimeSnapshot; }
namespace sfxt::game { struct BattleAddresses; }

namespace sfxte {

ember::game::Replays& SfxtReplaysService();
void CancelReplayExport();
// One sample each render tick, on the game thread. True when the menu owns the mouse and keyboard.
bool DrawReplayLayer(const sf4e::NetplayFacade::RuntimeSnapshot& snapshot, bool shellShown);
void ObserveReplay(void* system, const sfxt::game::BattleAddresses& addresses);
void DrawReplayMeter();

} // namespace sfxte
