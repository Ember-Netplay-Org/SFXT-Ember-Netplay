#pragma once

// Each team's result counters in the battle's time state (docs/design/EMBER_ROLLBACK_CORE.md sections 3.3 R38 and 4.9):
// the time state's team vector (+0x74, {begin, end}, 0x304 bytes a team) holds per team, as words from +0x40: the match
// won, matches played (+0x44), wins, rounds played, rounds won (+0x50), rounds lost, then finish types. A match's result
// is in once its teams count it as played. Mapped by FRaccie from the first winner-stays test's matches (TEARDOWN,
// src/sfxt/Sidecar.cxx ReadTeamResults at 181e35da; MIT, see LICENSE). The counters are part of the gap list (E5), so a
// save's live values are the saved ones. Includes: the standard library.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>

namespace sfxt::game {

// The time state's team vector {begin, end} and one team's size; a team's matches played and rounds won.
constexpr std::size_t kTeams = 0x74, kTeamSize = 0x304, kMatchesPlayed = 0x44, kRoundsWon = 0x50;

struct TeamResults {
	int matchesPlayed[2] = {};
	int roundsWon[2] = {};
	friend bool operator==(const TeamResults&, const TeamResults&) = default;
};

// The two teams' counters; nothing when the state has fewer than two teams.
inline std::optional<TeamResults> ReadTeamResults(const std::uint8_t* timeState) {
	if (!timeState) return std::nullopt;
	const std::uint8_t* teams[2];
	std::memcpy(teams, timeState + kTeams, sizeof teams);
	if (!teams[0] || teams[1] < teams[0] || static_cast<std::size_t>(teams[1] - teams[0]) < 2 * kTeamSize) return std::nullopt;
	TeamResults results;
	for (std::size_t side = 0; side < 2; ++side) {
		std::memcpy(&results.matchesPlayed[side], teams[0] + side * kTeamSize + kMatchesPlayed, sizeof(int));
		std::memcpy(&results.roundsWon[side], teams[0] + side * kTeamSize + kRoundsWon, sizeof(int));
	}
	return results;
}
// Native Watch deliberately leaves the Versus counters alone. Match::Director
// publishes a per-game score in the saved time state (S 81BA70 / C 816870).
struct ReplayScore {
	int rounds = 0;
	int won[2] = {};
	int winner = -1;
	bool complete = false;
};

inline ReplayScore ReadReplayScore(const std::uint8_t* timeState) {
	const auto field = [timeState](std::size_t offset) {
		int value;
		std::memcpy(&value, timeState + offset, sizeof value);
		return value;
	};
	ReplayScore score;
	score.rounds = field(0x200);
	constexpr int maxRounds = 7;
	if (score.rounds < 1 || score.rounds > maxRounds) return {};
	if (field(0x3AC) != 1 || field(0x3C0) != score.rounds) return score;
	score.winner = field(0x3B0);
	score.complete = true;
	for (int i = 0; i < score.rounds; ++i) {
		const auto at = 0x208 + static_cast<std::size_t>(i) * 0x3C;
		const int side = field(at);
		if ((side == 0 || side == 1) && field(at + 0x10)) ++score.won[side];
	}
	return score;
}

} // namespace sfxt::game
