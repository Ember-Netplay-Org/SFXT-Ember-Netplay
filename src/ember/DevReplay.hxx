#pragma once

// A developer's replay with no hands on the copy (docs/guides/DEV_SWITCHES.md; a lab build's):
//   SFXT_DEV_REPLAY=<path>[,p<side>:<frames>]   the replay at <path> plays from the main menu once, as the Replays screen's
//                                               Watch plays it; with p1:<n> or p2:<n> that side's inputs come n frames
//                                               late (1..8): GGPO's guesses and rollbacks on the recorded match
//                                               (netplay::ReplaySeat::late), its checkpoints compared with the file's;
//                                               a path with a comma in it takes a late part after it (,p2:0: on time)
// Every step logs a "dev replay:" line; the playback's own lines are "replay:". Game thread (Ember's tick).

namespace sfxte {

// Once per Ember tick, from the dev room's tick.
void TickDevReplay();

} // namespace sfxte
