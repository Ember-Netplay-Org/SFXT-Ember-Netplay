#pragma once

// The voice a fighter is launched with, as the battle request names it (chara info +0x18): the character's own default
// voice, Japanese or English. The value is the game's: S 0xBBFEB0 picks the _J or the _E cue sheet from it, 0 asking the
// character data (S 0x489380), and the game's select copies the player's per-character sound option here (S 0x9A8D00).
// Every fighter of a request carries one, so both machines of a match must name the same: Ember's seat payload carries
// each player's choice with their picks (SfxtPick). Includes: the C++ library alone (the room host builds it too).

#include <cstdint>
#include <optional>

namespace sfxt::game {

enum class Voice : std::uint8_t { Default = 0, Japanese = 1, English = 2 };

// The voice a stored number names (a save's option, a seat's payload, a replay's header); none for a number the game has
// no voice for.
constexpr std::optional<Voice> VoiceFrom(std::uint32_t value) {
	if (value > static_cast<std::uint32_t>(Voice::English)) return std::nullopt;
	return static_cast<Voice>(value);
}

} // namespace sfxt::game
