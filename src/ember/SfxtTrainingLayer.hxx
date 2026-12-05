#pragma once

// Training's layer of Ember's overlay (docs/design/EMBER_TRAINING.md): everything of Training the shell (SfxtShell) asks
// at its seams, so the shell holds no Training branch of its own, as fight chat's layer is SfxtFightChat:
//   - its input: go now on a room's call (Enter where the key arrives, as SF4 and SFV Ember take it; the pad's View in
//     the game's pad update, the pads held until View is released, so the game, whose Training resets the position with
//     View, never sees it), the lab's chord and controls (SfxtTrainingHost), and F10 in a room's Training (the lab's Back
//     to room);
//   - what it draws over the Training battle, as SFV Ember's SfvHud draws it over SFV's: the lab's HUD and controls
//     (SfxtTrainingHost), and while the player waits in Training from a room, one line under the game's life bars and
//     partner portraits saying where they stand there (room, table, opponent or queue, unread chat), and when their match
//     is ready the call's band across the middle ("YOUR MATCH IS READY", who sat down, go now's prompt).
// Game thread: the window procedure, the pad update and the overlay's frame are all the game thread here.

#include "sf4e/sf4e__NetplayFacade.hxx"

#include <windows.h>

#include <optional>

namespace sfxte::traininglayer {

using Snapshot = sf4e::NetplayFacade::RuntimeSnapshot;

// F10 is Training's (the lab's Back to room) while a room's Training battle runs, where Ember's menu is not available.
bool OwnsF10(const Snapshot& snapshot);

// The game's pad update. `xinput`: the menu device's XInput buttons (input::xinput's), none for another device;
// `menuHolds`: Ember's menu holds the pads. True while Training holds the game's menu pads: go now's View until it is
// released, the lab's controls open, or the lab's chord (whose Start must not open the game's pause menu).
bool PadUpdate(const Snapshot& snapshot, std::optional<unsigned> xinput, bool menuHolds, bool focused);

// The lab's controls are open: the menu pad drives them as it drives Ember's menu.
bool ControlsOpen();

// A window message before Ember's menus see it: true when go now's Enter took it (a fresh press the call takes is the
// call's, and so are its repeats and its character; its release goes on). `free`: the window has the focus and nothing
// of Ember's holds its keys.
bool TakeMessage(UINT message, WPARAM w, LPARAM l, bool free);
// The window lost the focus or the display is reset: the next Enter is a fresh one.
void Release();

// Inside the overlay's frame, after the shell: one frame over the Training battle, if one runs. `focused`: the game's
// window has the focus (Enter can go now; else only the pad can). True while the lab's controls take the keys and the
// mouse as Ember's menu does.
bool Draw(const Snapshot& snapshot, bool shellShown, unsigned unread, bool focused);

} // namespace sfxte::traininglayer
