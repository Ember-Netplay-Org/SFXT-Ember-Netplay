#pragma once

// Who has the game's Customize mode (docs/design/EMBER_COSTUMES.md): the player's visit to the editor for a fighter of
// their team (EditorJourney: the shell away, the game has the input, the editor saves as it is left, the shell back on
// the picker with the look updated), or the automatic pass of costume pictures under the shell (CostumePass: it steps
// aside for a match or a visit and goes on after), or nobody. A visit takes the mode over from the pass where it is.
// The pictures are SfxtLookCache's, the save's colours SfxtSaveColours'. Game thread.

#include "ember/SfxtCustomizeFlow.hxx"

#include <optional>

struct IDirect3DDevice9;

namespace sfxte::costumes {

// Each presented frame, as the game drew it and before Ember draws (EmberHost).
void Frame(IDirect3DDevice9* device);

// A visit to the editor for `fighter` (a roster id) in `costume`, editing custom slot `slot`; refused with the reason the
// picker shows. The seat's state is read from the runtime.
std::optional<EditRefusal> Edit(int fighter, int costume, int slot);
// Ember's way out of the editor (F10): the game's own Back, which saves.
void LeaveEditor();
// The player is in the game's editor (or on the way in or out): the shell stays away and the game has the input.
bool PlayerInEditor();
// Where the player's seat stands for a change of look: free, Ready, or a match on its way (the room's rule).
SeatState Seat();
// How the last visit ended, once.
std::optional<EditResult> TakeEditResult();

// The pass has the game in the Customize mode under the shell: to the runtime the main menu is in front.
bool PassHoldsGame();

} // namespace sfxte::costumes
