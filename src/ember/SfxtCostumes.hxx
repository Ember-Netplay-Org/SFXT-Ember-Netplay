#pragma once

// Who has the game's Customize mode (docs/design/EMBER_COSTUMES.md): only the player, on a visit to the editor for a
// fighter of their team (EditorJourney: the shell away, the game has the input, the editor saves as it is left and,
// while the colours it is left on have no picture, the mode is entered again for a moment to take it; the shell back on
// the picker with the look updated). Nothing else ever moves the game into the mode. The save's colours are SfxtSaveColours'.
// Game thread.

#include "ember/SfxtCustomizeFlow.hxx"
#include "ember/SfxtLookCache.hxx"

#include <optional>

struct IDirect3DDevice9;

namespace sfxte::costumes {

// Each presented frame, before Ember draws on it (EmberHost): the pictures' folder opened, the player's visit stepped,
// and the frame of a picture being taken read.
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
// The picture the picker shows for `fighter` (a roster id) in `costume` wearing custom slot `custom` (none: the
// costume's own colours): the slot's picture while the save holds the colours it was taken in, else the costume's own.
std::optional<LookPicture> PictureFor(int fighter, int costume, std::optional<int> custom);

} // namespace sfxte::costumes
