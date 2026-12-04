#pragma once

// The game's Customize editor as Ember drives it (docs/design/EMBER_COSTUMES.md, "The editor"): the mode's select hands
// the editor the fighter Ember names, the editor shows the costume and edit slot Ember names, and for a picture of a
// costume's own colours the editor shows them with no part highlighted and no button guide, without touching what the
// player saved. Two hooks:
//   - the select's cursor fighter (the Customize mode's CharaSelect::Finished handler reads it): while a fighter is
//     chosen (ChooseFighter), the select's confirm opens that fighter, wherever the cursor is;
//   - the editor manager's per-frame state: the manager is noted (fighter, costume, slot), the asked costume is shown
//     (manager vtbl[0]) and, in picture mode, the selected cluster's pulse and the button guide are turned off and the
//     shown slot's preview colours are the costume's own.
// The mode itself is entered and left by MenuFlow (EnterCustomize) and menu presses (PressMenuButton); this module never
// presses. Game thread.

#include "BattleAddresses.hxx"
#include "HookSet.hxx"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace sfxt::game {

// What the editor showed on its last frame.
struct EditorView {
	std::uint32_t frames = 0; // the editor's frames since the process started: unchanged from one game frame to the next = closed
	std::string fighter;      // its three-letter code
	int costume = -1;         // 0..2
	int slot = -1;            // 0..2
};

void InstallCustomizeEditor(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());

// The select's confirm opens `code` (three letters) until ClearFighter; how many times it has.
void ChooseFighter(std::string_view code);
void ClearFighter();
std::uint32_t FightersHandedOver();

EditorView Editor();
// On the editor's next frame: show `costume` (0..2) with edit slot `slot` (0..2). Dropped when the editor is closed.
void ShowCostume(int costume, int slot);
// Picture mode: no part pulses, no button guide, the shown slot's preview is the costume's own colours (ten 0 ids). Off:
// every preview of the open editor goes back to the colours the player decided (what the save holds).
void SetPictureMode(bool on);

} // namespace sfxt::game
