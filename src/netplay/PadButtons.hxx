#pragma once

// SFxT's pad word bits, shared by the rollback session, the replay reader and
// the training lab. Directions are the low nibble (1 up, 2 down, 4 left, 8
// right); the attack buttons are the six named below. HP is 0x200, not SF4's
// 0x400.

#include <cstdint>

namespace sfxt::netplay {

inline constexpr std::uint16_t kLp = 0x10;
inline constexpr std::uint16_t kMp = 0x20;
inline constexpr std::uint16_t kLk = 0x40;
inline constexpr std::uint16_t kMk = 0x80;
inline constexpr std::uint16_t kHp = 0x200;
inline constexpr std::uint16_t kHk = 0x800;
inline constexpr std::uint16_t kAttackButtons = kLp | kMp | kLk | kMk | kHp | kHk;
static_assert(kAttackButtons == 0xaf0, "SFxT's six attack buttons");

} // namespace sfxt::netplay
