// The lab's check of the game's sound command queues (the second cause of the SFTK+0x148D25 crash, still unnamed,
// 2026-11-22). Each Sound::Player (0x79DB30) queues 12-byte commands in an MSVC 2010 std::deque at +0x10: +4 the map
// (an array of block pointers), +8 its size, +0xC the offset, +0x10 the count; a block is malloc(0x1C) (Community
// fc1d9604, push_back 0x548CC0, grow 0x548D70). The crash finds a map slot holding 0x60 (or text): the map was written
// by someone else or freed and reused. A sound map is sound when every slot is null or a heap-like block pointer.
// Header-only, no Windows or game includes.
#pragma once

#include <cstddef>
#include <cstdint>

namespace sfxt::net {

constexpr std::size_t kDequeMap = 4, kDequeMapSize = 8, kDequeOffset = 0xC, kDequeCount = 0x10;
constexpr std::uint32_t kMaxDequeMap = 0x10000; // more slots than any queue grows to: the header itself is bad

// The first bad slot of a map (a value no block can have: below 64 KiB or not 8-aligned), or -1 when all are sound.
inline long BadMapSlot(const std::uint32_t* map, std::uint32_t size) {
	for (std::uint32_t i = 0; i < size; ++i) {
		const std::uint32_t slot = map[i];
		if (slot && (slot < 0x10000 || (slot & 7))) return static_cast<long>(i);
	}
	return -1;
}

} // namespace sfxt::net
