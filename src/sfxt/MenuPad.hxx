#pragma once

#include <cstdint>

// The game's menu pad bits (Community v1.1 pad log, SFXT_PAD_LOG=1): the words of a menu pad entry (held, pressed,
// repeat) that the select screens' drive and the notices read and write. Start (0x4000) is fastboot::kStartButton
// (FastBoot.hxx), which the title and the pause test.
namespace sfxt::menupad {

// Confirm (keyboard Enter, pad START/decide) and Back.
constexpr uint32_t kConfirm = 0x40, kBack = 0x80;

} // namespace sfxt::menupad
