#pragma once

// The pads Ember's shell reads in SFxT: XInput's four slots, read through XInputGetState as the game reads its own (its
// PadDevice is an XInput slot), in the library's layouts (common/PadKind.hxx). The keyboard reaches Ember's menu
// through the window's messages (the overlay), so it needs no reading here. DirectInput sticks are not read: the game's
// own menus take them, Ember's do not yet. Any thread.

#include <cstdint>

namespace sfxte::pads {

constexpr int kSlots = 4;

struct Pad {
	bool connected = false;
	// The directions (1 up, 2 down, 4 left, 8 right) from the D-pad or the left stick, as Ember's menus read them.
	unsigned directions = 0;
	// The buttons in the library's physical XInput layout (input::xinput::Physical): A, B, Start, View...
	unsigned physical = 0;
};

Pad Read(int slot);

} // namespace sfxte::pads
