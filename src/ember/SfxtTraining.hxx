#pragma once

// SFxT's Training under Ember's runtime (docs/design/EMBER_TRAINING.md): the library's Training service
// (ember::game::Training) over the game's own Training mode (game/TrainingMode), as SFV Ember's is over SFV's.
//   - From Ember's Home: Training select (the player's team, the dummy's team, the stage), whose Start loads the game's
//     Training battle with them and no game menu. From a room's "Wait in Training": the battle at once, with the room's
//     pick and the last dummy; the room stays joined.
//   - While a room member trains, the room shows them in Training (the runtime's SayTraining reads ControlsAvailable),
//     and an opponent who sits down calls them back: the battle leaves for the main menu after the call's countdown
//     (the library's training::CallFollower), the way the game's own pause menu leaves it, and the shell opens on their table.
//   - Go now cuts the countdown short (the pad's View, Enter: SfxtTrainingLayer); F10 in a room's Training goes back to the
//     room (the lab's hotkeys: SfxtTrainingHost).
// Ember's lab over the battle (recordings, the dummy's reply, the meter, the hitboxes) is SfxtTrainingLab's and
// SfxtTrainingHost's; the dummy's settings, gauges, the game's own one-slot record and playback, reset, key display and
// attack data stay the game's pause menu's. Game thread; the call is set from the runtime's tick (SetCall), so the view
// and the call are behind a lock.

#include "game/TrainingMode.hxx"

#include "sf4e/sf4e__GameAdapter.hxx"
#include "training/CallFollower.hxx"

#include <cstdint>
#include <optional>

namespace sfxte {

// The library's Training service for SFxT, which SfxtGame's adapter hands out.
ember::game::Training& SfxtTrainingService();

// Once per presented frame, after Ember's tick has set the call (EmberHost): which Training battle runs, the call's
// countdown on it.
void TrainingFrame();

// What the overlay draws over a Training battle (SfxtTrainingLayer), as the library's call follower publishes it: whether
// one runs, its generation, whether it is paused (the game's pause menu: no battle update since the last frame), and the
// call's countdown (frames left, 0 when none counts, and the call it counts for).
using TrainingView = sf4e::training::CallFollower::View;
TrainingView ReadTrainingView();

// The player's own return to their room from the Training battle (F10): it leaves at the next frame that may, as a
// call's countdown ends it, and the shell opens on the room. False while a call's count runs or the player asked already.
bool LeaveTrainingToRoom();
// What the shell is asked to open, once per request: Training select (Home's Training row, or the game's pause menu's
// Character Select), or the room (the player's return above).
enum class TrainingShellOpen { None, Select, Room };
TrainingShellOpen TakeTrainingShellOpen();

// Training select's Start, at the idle main menu: the player's team against the dummy's on the player's stage.
void StartTrainingFromSelect();

// The dummy's action every Training launch from now on starts its battle with (the game's pause menu changes it in the
// battle); none leaves the game's own. A developer's run sets it (SFXT_DEV_TRAINING_DUMMY). Game thread.
void SetTrainingDummy(std::optional<sfxt::game::DummyAction> action);

} // namespace sfxte
