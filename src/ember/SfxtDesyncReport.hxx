#pragma once

// What SFxT Ember's desync report says (the library's platform/DesyncReport.hxx has the shared parts and
// docs/design/DESYNC_REPORTS.md the pipeline): the match's id, which pairs both players' reports in one Bugsink issue,
// and the comment, from what the game knows as the room client's check finds the battle's first mismatch
// (SfxtVerification). Its first line is the library's title, "SFxT desync: build <hash> match <id>". The rest: this copy,
// both teams with their gems, the stage, the checkpoint with both hashes, the session's numbers and the match build.
// SFxT's checkpoints carry one overall hash, so a report has no region lines: the two players' log tails (their
// "checkpoint:" lines) show the first checkpoint that differs. Pure: SfxtDesyncReporter gathers and writes.

#include "platform/DesyncReport.hxx"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace sfxte::desync {

// A fighter as the room's match launched it.
struct FighterFacts {
	std::string code; // the game's three letters
	int costume = 0;  // from 0
	int colour = 0;   // the colour file, from 0
	std::array<std::uint16_t, 5> gems{}; // gem ids, 0xFFFF for an empty slot
};
struct TeamFacts {
	FighterFacts point, partner;
};

// Everything the game knows of a desync as it finds it.
struct Facts {
	sf4e::reports::desync::Seen seen = sf4e::reports::desync::Seen::Fighter;
	std::string seat; // this copy's, as logs name it (netplay::Label): "P2", "P1's partner"; empty where not known
	// The room's match (both players' copies share all of it; 0 where not known): the room's epoch, the table, the
	// table's match generation, the game of the set (1 for the first) and the round of the match at the check.
	std::uint64_t roomEpoch = 0;
	int table = -1;
	std::uint64_t generation = 0;
	unsigned game = 0;
	int round = 0;
	bool teamsKnown = false;
	std::array<TeamFacts, 2> teams; // P1, P2
	std::string stage;              // the stage's three letters and floor; empty when not known
	// The checkpoint whose hash differs, both hashes, and the session around it.
	int frame = 0;
	std::uint64_t local = 0;
	std::uint64_t remote = 0;
	int confirmed = 0;
	int delay = -1;
	std::uint64_t rollbacks = 0;
	int deepestRollback = 0;
	std::string matchBuild; // the game's build id, which both copies matched (ReadBuildId)
};

// "<room epoch, 16 hex digits>-<table>-<generation>.<game>.<round>", or "unknown" without a room.
std::string MatchId(const Facts& facts);
// The whole comment, the library's title first, at most the intake's characters.
std::string Comment(const Facts& facts, std::string_view buildId);

} // namespace sfxte::desync
