// The GGPO input delay for a battle of 2-4 machines (BUILD_PLAN D20, TEST_PLAN §3.5). SFxT's formula is kept as it is
// (proven in the field; Ember's 1..3 bands are a later, separate change): the one-way latency plus a frame,
//   delay = clamp(1 + (medianRttMs + 16) / 34, 2, 4)
// over the median of the last pings (the sidecar keeps 16 a peer). With several fighters it takes the worst link: the
// largest median round trip to any other fighting machine, since every machine's delay must cover the slowest input
// it waits for. Fighters with no ping yet do not count; with none at all the delay is 2.
// The order of precedence, as today: SFXT_DELAY, then the player's room choice (0 = Auto), then Auto.
// Header-only, no Windows or game includes.
#pragma once

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <optional>
#include <string_view>
#include <system_error>
#include <vector>

namespace sfxt::net {

constexpr int kAutoDelayMin = 2;
constexpr int kAutoDelayMax = 4;
constexpr int kDelayBeforeAnyPing = kAutoDelayMin;
// The pings the median is taken over (the sidecar's g_pings ring).
constexpr size_t kMedianPings = 16;
// SFXT_DELAY accepts 0 up to this: GGPO's prediction window is 8 frames, and a delay past it only adds lag.
constexpr int kMaxDelayOverride = 8;

// The upper median, as the sidecar has always taken it (sorted[size / 2]); nullopt with no pings. Only the newest
// kMedianPings count (the vector is oldest first).
inline std::optional<int> MedianPingMs(std::vector<int> pings) {
	if (pings.empty()) return std::nullopt;
	if (pings.size() > kMedianPings) pings.erase(pings.begin(), pings.end() - kMedianPings);
	std::sort(pings.begin(), pings.end());
	return pings[pings.size() / 2];
}

// Auto for one round trip.
constexpr int AutoDelayForRttMs(int medianRttMs) {
	// Parenthesised: the sidecar includes windows.h, whose max macro would otherwise expand here.
	return std::clamp(1 + ((std::max)(medianRttMs, 0) + 16) / 34, kAutoDelayMin, kAutoDelayMax);
}

// SFXT_DELAY: a whole number of frames, 0..kMaxDelayOverride. Anything else is ignored (atoi used to turn a typo into
// delay 0).
inline std::optional<int> ParseDelayOverride(const char* text) {
	if (!text) return std::nullopt;
	const std::string_view s(text);
	int value = 0;
	const auto [at, error] = std::from_chars(s.data(), s.data() + s.size(), value);
	if (s.empty() || error != std::errc{} || at != s.data() + s.size() || value < 0 || value > kMaxDelayOverride) return std::nullopt;
	return value;
}

struct DelayInputs {
	std::optional<int> override;          // ParseDelayOverride(getenv("SFXT_DELAY"))
	int roomChoice = 0;                   // the player's room setting in frames, 0 = Auto
	std::vector<std::vector<int>> pings;  // per other fighting machine, its round trips in ms, oldest first
};

struct DelayChoice {
	int frames = kDelayBeforeAnyPing;
	std::optional<int> worstMedianMs; // the link Auto used, if any
	enum class Source { Override, Room, Auto, NoPing } source = Source::NoPing;
};

inline DelayChoice ChooseDelay(const DelayInputs& in) {
	DelayChoice choice;
	for (const std::vector<int>& peer : in.pings)
		if (const std::optional<int> median = MedianPingMs(peer); median && (!choice.worstMedianMs || *median > *choice.worstMedianMs))
			choice.worstMedianMs = median;
	if (in.override) {
		choice.frames = *in.override;
		choice.source = DelayChoice::Source::Override;
	} else if (in.roomChoice > 0) {
		choice.frames = in.roomChoice;
		choice.source = DelayChoice::Source::Room;
	} else if (choice.worstMedianMs) {
		choice.frames = AutoDelayForRttMs(*choice.worstMedianMs);
		choice.source = DelayChoice::Source::Auto;
	}
	return choice;
}

} // namespace sfxt::net
