#pragma once

// SFxT's Training under Ember's runtime (docs/design/EMBER_TRAINING.md): the library's Training service
// (ember::game::Training) over the game's own Training mode (game/TrainingMode), as SFV Ember's is over SFV's.
//   - From Ember's Home: Training select (the player's team, the dummy's team, the stage), whose Start loads the game's
//     Training battle with them and no game menu. From a room's "Wait in Training": the battle at once, with the room's
//     pick and the last dummy; the room stays joined.
//   - While a room member trains, the room shows them in Training (the runtime's SayTraining reads ControlsAvailable),
//     and an opponent who sits down calls them back: the battle leaves for the main menu after the call's countdown
//     (training::LeaveCountdown), the way the game's own pause menu leaves it, and the shell opens on their table.
//   - Go now cuts the countdown short (the pad's View, Enter: SfxtShell); F10 in a room's Training goes back to the room.
// Everything of the battle itself (dummy, gauges, record and playback, reset, key display, attack data) is the game's
// pause menu's. Game thread.

#include "game/TrainingMode.hxx"

#include "sf4e/sf4e__GameAdapter.hxx"

#include <cstdint>

namespace sfxte {

// The library's Training service for SFxT, which SfxtGame's adapter hands out.
ember::game::Training& SfxtTrainingService();

// Once per presented frame, after Ember's tick has set the call (EmberHost): which Training battle runs, the call's
// countdown on it.
void TrainingFrame();

// What the overlay draws over a Training battle (SfxtTrainingHud): whether one runs, its generation, whether it is
// paused (the game's pause menu: no battle update since the last frame), and the call's countdown (frames left, 0 when
// none counts, and the call it counts for).
struct TrainingView {
	bool available = false;
	std::uint64_t generation = 0;
	bool paused = false;
	int leavingIn = 0;
	std::uint64_t leavingCall = 0;
};
TrainingView ReadTrainingView();

// The player's own return to their room from the Training battle (F10): it leaves at the next frame that may, as a
// call's countdown ends it, and the shell opens on the room. False while a call's count runs or the player asked already.
bool LeaveTrainingToRoom();
// That return, once, for the shell.
bool TakeTrainingRoomReturn();
// Training select asked for: Home's Training row, or the game's pause menu's Character Select. Once per request.
bool TakeTrainingSelectRequest();

// Training select's Start, at the idle main menu: the player's team against the dummy's on the player's stage, the
// dummy acting as the game's Training option says (a developer's run may set it: TrainingLaunch::dummyAction).
void StartTrainingFromSelect(int dummyAction = sfxt::game::TrainingLaunch::kGameDummy);

} // namespace sfxte
