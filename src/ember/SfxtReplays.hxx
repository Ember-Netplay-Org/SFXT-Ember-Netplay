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
//   Stop watching while a replay plays, the pad's View or Esc (Capabilities::replayStop, which SFxT's replay player
//                 offers alone of the replay controls: the game has no pause menu over its replays). The service
//                 publishes the playback (Playback(): a replaytransport::View with its session and the offer, armed
//                 while Stop acts); the shell reads the keys and asks (AskReplayStop), and the service's status tick
//                 stops it (ReplayPlayback::Stop). The replay then ends as at its last frame: Ember's menu comes back
//                 on Replays
// Nothing else: no game replay list, video, meter, inputs, seek, takeover, sets or public archive (each capability off).

#include "common/ReplayTransport.hxx"

#include <atomic>
#include <cstdint>

namespace ember::game {
class Replays;
}

namespace sfxte {

ember::game::Replays& SfxtReplaysService();

// Stop watching acts on `playback` (the runtime snapshot's replays.playback): a replay's session plays (View::armed)
// and the game offers it (Offer::stop).
inline bool StopActs(const sf4e::replaytransport::View& playback)
{
	return playback.playback && playback.armed && playback.offer.stop;
}

// Stop watching asked under a playback's session (View::session), as the asker read it: any thread asks, and the
// service takes the ask for the session that plays now, so one made under an earlier playback never stops a later one.
// Taken once; sessions count from 1.
class StopAsk {
public:
	void Ask(std::uint32_t session) { asked_.store(session); }
	bool Take(std::uint32_t playing) { return asked_.exchange(0) == playing && playing != 0; }

private:
	std::atomic<std::uint32_t> asked_{0};
};

// The shell's Stop watching (the pad's View, Esc) for the playback whose session it read; the service's next status
// tick stops it if it still plays. Any thread.
void AskReplayStop(std::uint32_t session);

} // namespace sfxte
