#pragma once

#include <cstdint>

// The game's menu pad bits (Community v1.1 pad log, SFXT_PAD_LOG=1): the words of a menu pad entry (held, pressed,
// repeat) that the main menu, the room overlay's game input and FLOW's presses read and write. Start (0x4000) is
// fastboot::kStartButton (FastBoot.hxx), which the title and the pause test.
namespace sfxt::menupad {

constexpr uint32_t kUp = 0x1, kDown = 0x2;
// Up, down, left and right together: any of them moves a menu's cursor.
constexpr uint32_t kDpad = 0xF;
// Confirm (keyboard Enter, pad START/decide) and Back.
constexpr uint32_t kConfirm = 0x40, kBack = 0x80;

// A message box's buttons as its pad poll (MessageBoxWindow vf5, C 0x9DFBC0) presses them (C 0x9DDA90): the pad bits
// 1, 2, 0x40 and 0x80 are its buttons 0 to 3 (Confirm is 2); -1 for any other bit.
constexpr int BoxButton(uint32_t bit) { return bit == kUp ? 0 : bit == kDown ? 1 : bit == kConfirm ? 2 : bit == kBack ? 3 : -1; }

} // namespace sfxt::menupad
