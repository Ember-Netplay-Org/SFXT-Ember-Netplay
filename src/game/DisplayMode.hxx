#pragma once

// The game's display mode as Ember's Borderless keeps it (PortAddresses display; DisplayPolicy says why). The app object
// holds the requested mode (76 bytes at +0xD4, its full-screen word at +0x110) and the flag that has the display update
// apply it (+0x124): the mode setter (C 0x57BD90 / S 0x57C030, the app's vtable slot 45) raises it, from the options,
// Alt+Enter and the window's WM_SIZE, and the start-up copy of the config (C 0x57C2C0) applies the mode itself. Two
// hooks, both stdcall on the app object:
//   - the display update (C 0x56CE20 / S 0x56D2D0, once a frame from the game's loop): every request it would read goes
//     through the caller's `requested` first, at its entry, before it reads the mode for the window and applies it;
//   - the config save (C 0x56EB30 / S 0x56EFE0, when the player keeps changed options and at the game's exit):
//     DISPLAY/FullScreen is written from the caller's `saved`, the mode's own word put back after.
// Game thread. Includes: the game's address table, HookSet and DisplayPolicy (Windows and Direct3D 9).

#include "DisplayPolicy.hxx"
#include "HookSet.hxx"
#include "PortAddresses.hxx"

namespace sfxt::game {

// What Ember does with the game's display mode, both always called: the request the display update goes on with, from
// the one the app object holds (DisplayPolicy::Hold), and the full screen the config save writes, from the mode's
// (DisplayPolicy::SavedFullScreen).
using RequestRule = ModeRequest(ModeRequest request);
using SaveRule = bool(bool modes);

// The display update and the config save of `table`'s build in the image at `image`, as hooks of `hooks`: they go in,
// verified, with the rest of the set, or not at all. Once per process.
void AttachDisplayMode(HookSet& hooks, const PortAddresses::Display& table, RequestRule& requested, SaveRule& saved,
	const void* image = MainImage());

} // namespace sfxt::game
