#pragma once

// Ember's shell (the library's ApplicationShell, through its ShellHost) drawn over SFxT by the overlay (SfxtOverlay), as
// SF4 Ember's sf4e__Overlay draws it over SF4 and SFV Ember's SfvShell over SFV. This is SFxT's part of it:
//   - the game's side of the shell's frame (ember::ShellGame): the player's team and stage (SfxtPickStore) and what the
//     shell says of them, and SFxT's pick screen (SfxtSelectionScreen);
//   - when the shell is shown (ui::OverlayPresentation): it opens by itself each time the game's main menu is entered,
//     and with Start on the menu's pad or F10 there; it hides while a match is prepared or played;
//   - who has the game's menu pads (ui::MenuPads, game/MenuPadHold): the shell while it is shown, and while a room is
//     joined at the main menu even when it is hidden (the game's own menu takes no input in a room:
//     input::NativeMenuLockFor), so the game's menu never sees a press meant for Ember; Start's press that opens the
//     shell is held from the game in the same pad update that sees it;
//   - who has the keyboard: the shell while it is shown with the focus (the overlay's capture), and a locked main menu
//     takes no key press either.
// The pad reaches the shell as it reaches SF4's: the runtime samples the menu's device (SfxtGame's ReadController) and
// publishes it in its snapshot, and the shell's navigation reads it from there (ui::ControllerNavigation).
//
// The shell runs once Ember's runtime runs (EmberHost); before that the overlay draws only the developer windows.

#include "ember/SfxtOverlay.hxx"

namespace sf4e::commands {
struct Ready;
}

namespace sf4e::ui {
struct ShellView;
}

namespace sfxte {

// The shell as the overlay draws it: its frame, its keys and the interface size (EmberHost adds the rest).
overlay::OverlayUi ShellUi();

// The game's menu pads' owner (game/MenuPadHold): asked once per pad update, before the game's menus read them. Start
// on the menu's pad asks for the shell here, and the press is held in this very update, as Start is the menus' confirm
// too. Game thread.
bool HoldsMenuPads();

// The game's main menu item that leads into its own online menus (game/MainMenuItems: LIVE Battle) was chosen: it is
// Ember's, and opens the shell on Online play; the game's own case never runs. Game thread.
bool TakeMainMenuItem(int item);

// The shell holds the pads now, or takes them where Start opens it (Input::MenuTakesPads). Any thread.
bool ShellTakesPads();
// The shell is on screen (or an open of it is under way). Any thread.
bool ShellShown();

// A lab build's change to each frame's shell view, after the game's own part of it (SidecarLayer::standInView); null: none.
// DllMain, before the shell's first frame.
void UseStandInView(void (*change)(sf4e::ui::ShellView& view));

// The pick a Ready carries, as the shell's own Ready gets it (ShellGame::AddPick: the picker's team and stage). Game
// thread.
void AddShellPick(sf4e::commands::Ready& ready);

} // namespace sfxte
