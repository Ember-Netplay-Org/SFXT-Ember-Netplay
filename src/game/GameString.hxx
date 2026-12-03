#pragma once

// The game's std::string (MSVC 2008's, 28 bytes): 16 bytes of characters inline below 16 characters, else a pointer to
// them; the size at +0x10, the capacity at +0x14, a last word nobody reads. The game hands names (flow rows, dialog ids,
// character and stage codes) by pointer, and takes a code by value too. Includes: the C++ library alone.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace sfxt::game {

// One the game reads. Up to 15 characters inline; a longer one points at `text`'s characters, which must outlive it
// (string literals), and such a one may only be passed by pointer (a callee that takes it by value frees its buffer).
struct GameString {
	char chars[16] = {};
	std::size_t size = 0, capacity = 15, unused = 0;
	explicit GameString(std::string_view text) : size(text.size()) {
		if (size < 16) {
			std::memcpy(chars, text.data(), size);
			return;
		}
		const char* outside = text.data();
		std::memcpy(chars, &outside, sizeof outside);
		capacity = size;
	}
};
static_assert(sizeof(GameString) == 28, "the game's std::string");

// The characters of one the game hands by pointer.
inline std::string_view ViewOf(const std::uint8_t* s) {
	const auto size = *reinterpret_cast<const std::size_t*>(s + 0x10);
	const auto capacity = *reinterpret_cast<const std::size_t*>(s + 0x14);
	const char* chars = capacity < 16 ? reinterpret_cast<const char*>(s) : *reinterpret_cast<const char* const*>(s);
	return {chars, size};
}

} // namespace sfxt::game
