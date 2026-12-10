#pragma once

// What SFxT Ember's desync report says (the library's platform/DesyncReport.hxx has the shared parts and
// docs/design/DESYNC_REPORTS.md the pipeline): the match's id, which pairs both players' reports in one Bugsink issue,
// and the comment, from what the game knows as the room client's check finds the battle's first mismatch
// (SfxtVerification). Its first line is the library's title, "SFxT desync: build <hash> match <id>". The rest: this copy,
// both teams with their gems, the stage, the checkpoint with both hashes, the parts whose sums differ, the session's
// numbers and the match build. Every part's sums on both copies are the report's detail lines (PartsDetail), ahead of
// the log's tail. Pure: SfxtDesyncReporter gathers and writes.

#include "netplay/CheckpointParts.hxx"
#include "platform/DesyncReport.hxx"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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

// Both copies' part sums of the checkpoint (netplay/CheckpointParts.hxx), each part named as the game's hash names it,
// and whether they could be compared.
struct PartFacts {
	std::string name;
	std::uint32_t here = 0, there = 0;
	bool Differs() const { return here != there; }
};
struct PartsFacts {
	sfxt::netplay::PartsCompared::Outcome outcome = sfxt::netplay::PartsCompared::Outcome::NoneHere;
	std::vector<PartFacts> parts;    // every part, in the game's order, when compared
	std::size_t here = 0, there = 0; // how many sums each copy has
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
	PartsFacts parts;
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
// "Parts that differ: <names>", or why none can be named: the comment's line, which the game's log gets too.
std::string PartsLine(const PartsFacts& parts);
// Every part's sums on this copy and the other, one line each, the differing ones marked; empty when not compared.
std::string PartsDetail(int frame, const PartsFacts& parts);

// This copy's hashed bytes of the parts whose sums differ, as state dump lines (battle/DumpLines.hxx), so both players'
// reports of one checkpoint pair word by word (tools/desyncpair.py). Whole parts, at most kBytesRoom characters of the
// intake's kLogBytes: the rest is the comment's, the sums' and the log tail's.
constexpr std::size_t kBytesRoom = 96 * 1024;
struct BytesFacts {
	std::string lines;     // the differing parts' lines
	std::size_t cut = 0;   // parts whose bytes did not fit this copy's save room
	std::size_t left = 0;  // parts left out for kBytesRoom
};
// The heading "Hashed bytes of the parts that differ ...", then "# sfxt state dump: frame <frame>, peers" and the lines
// (the form a lab state dump has: tools/desyncpair.py reads it), then in parentheses what was left out; without bytes
// (none: the checkpoint's save was no longer kept here) a line that says so; empty when no part differs.
std::string BytesDetail(int frame, const PartsFacts& parts, const std::optional<BytesFacts>& bytes);

} // namespace sfxte::desync
