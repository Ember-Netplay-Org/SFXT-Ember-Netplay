#pragma once

// Costumes and custom colours in SFxT Ember (docs/design/EMBER_COSTUMES.md): the one place the picker, the shell and the
// runtime reach them.
//   - The player's visit to the game's own Customize editor for a fighter of their team (EditorJourney): the shell hides,
//     the game has the input, the editor saves as it is left, and the shell is back on the picker with the look updated.
//   - The automatic pass (CostumePass): a full-body picture of every fighter in every costume, in its own colours, taken
//     under the shell at the main menu and kept in the settings folder's `looks`; it steps aside for a match or a visit.
//   - The player's custom colours as the save holds them (CustomizeData), and the payload a seat carries beside its pick:
//     the ten palette ids of each fighter wearing a custom colour, read from the save for the pick actually sent.
// Game thread (the overlay draws there, the sidecar turns the game's render thread off).

#include "ember/SfxtCustomizeFlow.hxx"
#include "ember/SfxtLook.hxx"

#include "common/SeatPayload.hxx"
#include "common/SelectionPick.hxx"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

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
// How the last visit ended, once.
std::optional<EditResult> TakeEditResult();

// The pass has the game in the Customize mode under the shell: to the runtime the main menu is still in front.
bool PassHoldsGame();
// "Costume pictures: 40 of 155" while the pass has work left and runs; empty otherwise.
std::string PassStatus();

// The picture of `fighter` (a roster id) in `costume`, in its own colours, once the pass has taken it.
std::optional<std::filesystem::path> PictureFile(int fighter, int costume);
// Grows with every picture taken (the picker loads new ones).
std::uint32_t PicturesTaken();

// An 8-bit colour of the Customize palette.
struct Chip {
	std::uint8_t r = 0, g = 0, b = 0;
	enum class Kind { Palette, OwnFirst, OwnSecond } kind = Kind::Palette; // ids 0 and 1: the costume's own two colours
};
// The chips of a custom slot of the player's save: one per colour cluster; none when the save cannot be read.
std::optional<std::array<Chip, looks::kClusters>> SlotChips(int fighter, int costume, int slot);

// The seat's payload for the pick the runtime sends (GameState::SeatPayloadFor): each custom colour's ten ids from the
// save, as the save holds them now.
sf4e::selection::SeatPayload PayloadFor(const sf4e::selection::Pick& pick);

} // namespace sfxte::costumes
