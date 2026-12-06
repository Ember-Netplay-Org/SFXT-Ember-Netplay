#pragma once

// The game's Customize editor as Ember drives it (docs/design/EMBER_COSTUMES.md, "The editor"): the mode opens straight
// into the editor on the fighter Ember names and leaves from it straight for the main menu, and for the picture of the
// colours the player left it on the editor shows the decided colours with no part highlighted and no button guide,
// without touching what the player saved. Two hooks and a flow redirect:
//   - the mode's start (CharaCustomize::ModeEvent slot 1) notes the mode while a fighter is chosen (ChooseFighter);
//   - that mode's first step is its select's way into the editor, with the mode's fighter set as the select's confirm
//     would set it, and the editor's Back is the select's way out of the mode: the select is never built;
//   - the editor manager's per-frame state: the manager is noted (fighter, costume, slot, the shown slot's decided
//     colours) and, in picture mode, the selected cluster's pulse and the button guide are turned off and the shown
//     slot's preview colours are its decided ones.
// The mode itself is entered by MenuFlow (EnterCustomize); this module never presses. Game thread.

#include "BattleAddresses.hxx"
#include "HookSet.hxx"
#include "PaletteIds.hxx"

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
	std::optional<Palette> decided; // the shown slot's colours as the player decided them (what its commit saves)
};

void InstallCustomizeEditor(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());

// Whether the hooks and the flow redirect are in (a mode with no select): without them Ember starts no visit.
bool EditorVisitsAvailable();
// A Customize mode started from now on opens the editor on `code` (three letters), with no select, until ClearFighter.
void ChooseFighter(std::string_view code);
void ClearFighter();

EditorView Editor();
// Picture mode: no part pulses, no button guide, the shown slot's preview is its decided colours (not the one the
// player's cursor is on).
void SetPictureMode(bool on);

} // namespace sfxt::game
