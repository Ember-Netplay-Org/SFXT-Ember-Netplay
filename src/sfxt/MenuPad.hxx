#pragma once

#include <cstdint>

// The game's menu pad bits (Community v1.1 pad log, SFXT_PAD_LOG=1): the words of a menu pad entry (held, pressed,
// repeat) that the main menu, the room overlay's game input and the room's walk to Versus read and write. Start (0x4000) is
// fastboot::kStartButton (FastBoot.hxx), which the title and the pause test.
namespace sfxt::menupad {

constexpr uint32_t kUp = 0x1, kDown = 0x2;
// Up, down, left and right together: any of them moves a menu's cursor.
constexpr uint32_t kDpad = 0xF;
// Confirm (keyboard Enter, pad START/decide) and Back.
constexpr uint32_t kConfirm = 0x40, kBack = 0x80;

} // namespace sfxt::menupad
