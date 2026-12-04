#pragma once

// What Ember draws over SFxT's Training battle (docs/design/EMBER_TRAINING.md), as SFV Ember's SfvHud draws it over
// SFV's: while the player waits in Training from a room, one line under the game's life bars and partner portraits
// saying where they stand there (room, table, opponent or queue, unread chat), and when their match is ready the call's
// band across the middle ("YOUR MATCH IS READY", who sat down, go now's prompt). Nothing over the game's pause menu or
// Ember's shell. Game thread, inside the overlay's ImGui frame.

#include "sf4e/sf4e__NetplayFacade.hxx"

namespace sfxte {

// One frame over the Training battle, if one runs. `focused`: the game's window has the focus (Enter can go now; else
// only the pad can).
void DrawTrainingHud(const sf4e::NetplayFacade::RuntimeSnapshot& snapshot, bool shellShown, unsigned unread, bool focused);

} // namespace sfxte
