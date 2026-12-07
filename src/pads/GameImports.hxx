#pragma once

// The game's pad imports, patched in SFTK.exe's own import table (the library's imports::PatchImports): xinput1_3's
// XInputGetState, XInputSetState and XInputGetCapabilities (ordinals 2, 3 and 4, the only way the exe imports them) and
// dinput8's DirectInput8Create. Only the exe's calls are answered: SDL, statically linked into the sidecar, and the
// sidecar's own XInput calls never pass through them.
//
// - A slot the controller layer holds (the library's common/XInputLayer) answers with its pad's state; any other is
//   XInput's while a thread of its own has seen a pad there, and answers "no pad" without asking when it has not
//   (pads/XInputWatch).
//   Every read is recorded (pads/PadRecord) for Ember's menus and the title's pick.
// - DirectInput8Create waits for the layer to place the pads (at most kStartLimitMs), then wraps the game's DirectInput
//   in the library's DirectInputFilter: a pad the layer serves is left out of the game's one enumeration of its game
//   controllers (S 0x5806A0, at the input driver's start), and a device the game made before then answers a neutral
//   state, so no pad reaches the game twice.

namespace sfxt::pads {

// Patches the imports, all or none; false when the exe lacks one of them (logged). DllMain, once, before the exe's entry
// point: the game creates its DirectInput at its input driver's start, after it.
bool PatchGameImports();

// Whether XInput itself has a pad in a slot, read beneath the patch: a real XInput pad, never the layer's (the layer
// thread's LayerSetup::realPadIn). The XInput watch's last answer, at most a second old; before its first pass, XInput's
// own (which may block: not on every frame). False before the imports are patched. Any thread.
bool PhysicalPadConnected(int slot);

} // namespace sfxt::pads
