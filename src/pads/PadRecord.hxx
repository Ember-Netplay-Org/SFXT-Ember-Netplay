#pragma once

// What the game last read from each XInput slot, whoever answered it (a real XInput pad or the controller layer): the
// game's XInput reads record it (pads/GameImports), and Ember's menus (SfxtPads) and the title's pick (Match.cxx) read
// it, so they see the pads exactly as the game does, as SFV Ember's menus do. Any thread.

#include <windows.h>

#include <xinput.h>

#include <array>
#include <cstdint>

namespace sfxt::pads {

// A slot as the game last read it: whether a pad answered, its XINPUT_GAMEPAD_* buttons, and the directions its left
// stick leans to (the D-pad's bits: 1 up, 2 down, 4 left, 8 right). Not connected until the game has read the slot.
struct PadSeen {
	bool connected = false;
	uint16_t buttons = 0;
	uint8_t stick = 0;
	bool leftTrigger = false, rightTrigger = false;
	// Anything held: a button or a direction.
	bool Held() const { return buttons != 0 || stick != 0; }
};

// The game's read of `slot` (its XInputGetState): `pad` when it answered, nothing when the slot is empty.
void Record(int slot, const XINPUT_GAMEPAD* pad);

PadSeen LastSeen(int slot);
// How many times the game has read each slot. It reads a connected slot on every pad update and an empty one on every
// fourth (one empty slot an update, in turn: S 0x580950), so a slot the layer starts answering is seen within four.
std::array<uint64_t, 4> Reads();
// The slot whose pad went from nothing held to something held most recently, -1 before any: the pad the player holds.
int PressedLast();

// The left stick's directions as the game's menus take them: past half the travel beyond its dead zone of 7849
// (S 0x580F80: (|x| - 7849) / 24918 > 0.5).
constexpr int kStickLean = 7849 + (32767 - 7849) / 2;
inline uint8_t StickDirections(const XINPUT_GAMEPAD& pad)
{
	return static_cast<uint8_t>((pad.sThumbLY > kStickLean ? 0x1u : 0u) | (pad.sThumbLY < -kStickLean ? 0x2u : 0u) |
		(pad.sThumbLX < -kStickLean ? 0x4u : 0u) | (pad.sThumbLX > kStickLean ? 0x8u : 0u));
}

} // namespace sfxt::pads
