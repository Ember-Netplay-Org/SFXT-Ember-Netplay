#pragma once

// The game's error box (PortAddresses errors; C 0x56CDF0 / S 0x56D2A0, the app object's vtable slot 63,
// MessageBoxW(game window, text, caption, 0x1010)): the box the game shows when a non-recoverable display error ends
// it. The box is owned by the game's window and blocks the game's thread. An owned box is hidden with its owner, and
// in full screen the game's window can be the minimised, topmost black screen players report: the box is never seen.
// Ember logs the error and its code, minimises the game's window and shows the same text without an owner, topmost
// and in front. Includes: Windows.

#include "HookSet.hxx"
#include "PortAddresses.hxx"

namespace sfxt::game {

// One line for the log (the sidecar's Log): the game's error text in UTF-8, with its code.
using ErrorLog = void (*)(const char* line);

// The error box of `table`'s build in the image at `image`, as a hook of `hooks`: it goes in, verified, with the rest of
// the set, or not at all. Once per process.
void AttachErrorBox(HookSet& hooks, const PortAddresses::Errors& table, ErrorLog log, const void* image = MainImage());

} // namespace sfxt::game
