#pragma once

// The pads Ember's shell reads in SFxT: XInput's four slots as the game last read them (pads/PadRecord), in the library's
// layouts (common/PadKind.hxx). The controller layer (common/XInputLayer) answers a slot no real XInput pad holds with a
// PlayStation or Switch pad, or a DirectInput stick, so every pad the game plays with reads here too. The keyboard
// reaches Ember's menu through the window's messages (the overlay), so it needs no reading here. Any thread.

namespace sfxte::pads {

constexpr int kSlots = 4;

struct Pad {
	bool connected = false;
	// The directions (1 up, 2 down, 4 left, 8 right) from the D-pad or the left stick, as Ember's menus read them.
	unsigned directions = 0;
	unsigned dpad = 0; // only deliberate D-pad presses seek or restart a replay
	// The buttons in the library's physical XInput layout (input::xinput::Physical): A, B, Start, View...
	unsigned physical = 0;
	unsigned triggers = 0; // analog LT/RT past the XInput threshold
};

Pad Read(int slot);

} // namespace sfxte::pads
