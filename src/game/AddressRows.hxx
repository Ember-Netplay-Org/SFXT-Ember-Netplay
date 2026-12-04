#pragma once

// What a typed address table's .cxx needs to build its rows from an X-macro table file (BattleAddresses.inc,
// PortAddresses.inc): a CODE row's signature as bytes, and a row's VA for one build. The standard library only.

#include <array>
#include <cstddef>
#include <cstdint>

namespace sfxt::game::rows {

// "55 8B ?? 83" as {0x55, 0x8B, -1, 0x83}: one entry per three characters, -1 for ??.
template <std::size_t N> constexpr std::array<short, N / 3> Sig(const char (&text)[N]) {
	auto hex = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
	std::array<short, N / 3> bytes{};
	for (std::size_t i = 0; i < bytes.size(); ++i) {
		bytes[i] = text[3 * i] == '?' ? short(-1) : short(hex(text[3 * i]) * 16 + hex(text[3 * i + 1]));
	}
	return bytes;
}

// A row's value for one build: the Steam column or the Community one.
constexpr std::uintptr_t Pick(bool steam, std::uintptr_t s, std::uintptr_t c) {
	return steam ? s : c;
}

} // namespace sfxt::game::rows
