#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

// The game's 32-bit address space as the effect modules see it: the identity in the game (hostOffset 0), a window onto
// a test buffer in the unit tests, so the tests run the same code against memory laid out as the game's.
namespace sfxt::game {

// An address in the 32-bit game.
using GameAddress = std::uint32_t;

struct GameMemory {
	std::uintptr_t hostOffset = 0;

	std::byte* At(GameAddress address) const {
		return reinterpret_cast<std::byte*>(static_cast<std::uintptr_t>(address) + hostOffset);
	}
	template <class T> T Load(GameAddress address) const {
		T value;
		std::memcpy(&value, At(address), sizeof value);
		return value;
	}
	template <class T> void Store(GameAddress address, const T& value) const { std::memcpy(At(address), &value, sizeof value); }
};

} // namespace sfxt::game
