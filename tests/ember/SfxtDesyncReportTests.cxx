// SFxT's desync report text (src/ember/SfxtDesyncReport): the match id that pairs both players' reports, the title
// that is the comment's first line, the body, from a full fixture and from one that knows nothing, and the parts whose
// sums differ with every part's sums as the detail lines.

#include "ember/SfxtDesyncReport.hxx"
#include "ember/SfxtVerification.hxx"

#include <doctest/doctest.h>

#include <string>
#include <string_view>

using namespace sfxte::desync;
namespace shared = sf4e::reports::desync;

namespace {

const std::string kBuild = "0123456789ab" + std::string(52, 'f');
constexpr std::uint16_t kEmpty = 0xFFFF;

FighterFacts Fighter(const char* code, int costume, int colour, std::array<std::uint16_t, 5> gems)
{
	return {code, costume, colour, gems};
}

Facts Sample()
{
	Facts facts;
	facts.roomEpoch = 0x1a;
	facts.table = 3;
	facts.generation = 7;
	facts.game = 2;
	facts.round = 1;
	facts.seat = "P2";
	facts.teamsKnown = true;
	facts.teams[0] = {Fighter("RYU", 1, 2, {3, 17, kEmpty, kEmpty, kEmpty}), Fighter("KEN", 0, 0, {kEmpty, kEmpty, kEmpty, kEmpty, kEmpty})};
	facts.teams[1] = {Fighter("KAZ", 0, 5, {1, 2, 3, 4, 5}), Fighter("NIN", 2, 1, {kEmpty, kEmpty, kEmpty, kEmpty, kEmpty})};
	facts.stage = "PIT";
	facts.frame = 1200;
	facts.local = 0xaa;
	facts.remote = 0xbb;
	facts.confirmed = 1210;
	facts.delay = 2;
	facts.rollbacks = 40;
	facts.deepestRollback = 7;
	facts.matchBuild = "sfxt/0.1.0-beta.3/0123456789abcdef";
	return facts;
}

bool Has(const std::string& text, std::string_view part)
{
	return text.find(part) != std::string::npos;
}

std::string FirstLine(const std::string& text)
{
	return text.substr(0, text.find('\n'));
}

} // namespace

TEST_CASE("the match id pairs both players' reports")
{
	CHECK(MatchId(Sample()) == "000000000000001a-3-7.2.1");
	CHECK(MatchId(Facts{}) == "unknown");
}

TEST_CASE("the title is the comment's first line")
{
	Facts facts = Sample();
	CHECK(FirstLine(Comment(facts, kBuild)) == "SFxT desync: build 0123456789ab match 000000000000001a-3-7.2.1");
	facts.seen = shared::Seen::Test;
	const std::string test = Comment(facts, kBuild);
	CHECK(FirstLine(test) == "SFxT desync (test): build 0123456789ab match 000000000000001a-3-7.2.1");
	CHECK(Has(test, "This copy: P2; a developer's forced desync (SFXT_DEV_DESYNC), not a field report"));
	facts.seen = shared::Seen::Watcher;
	const std::string watcher = Comment(facts, kBuild);
	CHECK(FirstLine(watcher).starts_with("SFxT desync seen by a watcher: build 0123456789ab match "));
	CHECK(Has(watcher, "This copy: a watcher; its view went on"));
	CHECK(Has(watcher, "00000000000000bb at a fighter"));
}

TEST_CASE("a mismatch ends a fighter's fight and is a watcher's diagnostic; a forced one is a test's")
{
	using sfxte::verification::MismatchOf;
	CHECK(MismatchOf(false, false).seen == shared::Seen::Fighter);
	CHECK(MismatchOf(false, false).endsFight);
	CHECK(MismatchOf(true, false).seen == shared::Seen::Watcher);
	CHECK_FALSE(MismatchOf(true, false).endsFight);
	CHECK(MismatchOf(false, true).seen == shared::Seen::Test);
	CHECK(MismatchOf(false, true).endsFight);
	CHECK(MismatchOf(true, true).seen == shared::Seen::Test);
	CHECK_FALSE(MismatchOf(true, true).endsFight);
}

TEST_CASE("the body names both teams, their gems and the checkpoint")
{
	const std::string comment = Comment(Sample(), kBuild);
	CHECK(Has(comment, "Room 000000000000001a, table 3, match 7, game 2 of the set, round 1\n"));
	CHECK(Has(comment, "This copy: P2\n"));
	CHECK(Has(comment, "P1: RYU costume 1 colour 2, gems 3 17; partner KEN costume 0 colour 0, gems none\n"));
	CHECK(Has(comment, "P2: KAZ costume 0 colour 5, gems 1 2 3 4 5; partner NIN costume 2 colour 1, gems none\n"));
	CHECK(Has(comment, "Stage: PIT\n"));
	CHECK(Has(comment, "Checkpoint 1200: 00000000000000aa here, 00000000000000bb at the other player; confirmed to 1210\n"));
	CHECK(Has(comment, "Input delay 2; 40 rollbacks, the deepest 7 frames\n"));
	CHECK(Has(comment, "Match build sfxt/0.1.0-beta.3/0123456789abcdef\n"));
}

TEST_CASE("the parts that differ are named, and every part's sums are the detail")
{
	using Outcome = sfxt::netplay::PartsCompared::Outcome;
	Facts facts = Sample();
	facts.parts.outcome = Outcome::Compared;
	facts.parts.here = facts.parts.there = 3;
	facts.parts.parts = {{"Chara::Detail::Actor", 0x11, 0x11}, {"E12 camera", 0x22, 0x23}, {"sim stream", 0x33, 0x34}};
	CHECK(Has(Comment(facts, kBuild), "\nParts that differ: E12 camera, sim stream\n"));
	CHECK(PartsDetail(1200, facts.parts) ==
	      "Part sums at checkpoint 1200, here and at the other copy:\n"
	      "00000011 00000011 Chara::Detail::Actor\n"
	      "00000022 00000023 E12 camera (differs)\n"
	      "00000033 00000034 sim stream (differs)\n");
	facts.parts.parts[1].there = 0x22;
	facts.parts.parts[2].there = 0x33;
	CHECK(PartsLine(facts.parts) == "Parts that differ: none; every part's sum is equal, only the hash differs");

	PartsFacts other;
	other.outcome = Outcome::OtherLists;
	other.here = 35;
	other.there = 34;
	CHECK(PartsLine(other) == "Parts that differ: not known; the copies list 35 and 34 parts");
	CHECK(PartsDetail(1200, other).empty());
	other.outcome = Outcome::NoneThere;
	CHECK(PartsLine(other) == "Parts that differ: not known; the other copy sent no part sums");
	CHECK(PartsLine(PartsFacts{}) == "Parts that differ: not known; this copy kept no part sums for the checkpoint");
}

TEST_CASE("the differing parts' hashed bytes follow the sums, under the heading the pairing tool finds")
{
	using Outcome = sfxt::netplay::PartsCompared::Outcome;
	PartsFacts parts;
	parts.outcome = Outcome::Compared;
	parts.here = parts.there = 2;
	parts.parts = {{"Chara::Detail::Actor", 0x11, 0x11}, {"E2 fighter tail", 0x22, 0x23}};
	BytesFacts bytes;
	bytes.kept = true;
	bytes.lines = "E2 fighter tail #0 +0x0 0011\nE2 fighter tail #1 +0x0 2233\n";
	bytes.written = 2;
	CHECK(BytesDetail(30, parts, bytes) ==
	      "\nHashed bytes of the parts that differ at checkpoint 30, this copy's (tools/desyncpair.py pairs them with the other "
	      "player's report):\n"
	      "# sfxt state dump: frame 30, peers\n"
	      "E2 fighter tail #0 +0x0 0011\n"
	      "E2 fighter tail #1 +0x0 2233\n");

	bytes.unkept = 1;
	bytes.cut = true;
	bytes.left = 2;
	CHECK(Has(BytesDetail(30, parts, bytes), "2233\n(1 part kept no bytes (past the save's room); 2 parts left out, past the report's room)\n"));
	bytes = {};
	CHECK(BytesDetail(30, parts, bytes) == "\nHashed bytes of the parts that differ: not kept; checkpoint 30's save was gone here\n");

	parts.parts[1].there = 0x22; // no part differs: nothing to pair
	CHECK(BytesDetail(30, parts, BytesFacts{true}).empty());
	CHECK(BytesDetail(30, PartsFacts{}, BytesFacts{true}).empty());
}

TEST_CASE("what is not known says so")
{
	const std::string comment = Comment(Facts{}, kBuild);
	CHECK(FirstLine(comment) == "SFxT desync: build 0123456789ab match unknown");
	CHECK(Has(comment, "Room not known\n"));
	CHECK(Has(comment, "This copy: seat not known\n"));
	CHECK(Has(comment, "Teams not known\n"));
	CHECK(Has(comment, "Stage: not known\n"));
}

TEST_CASE("a long stage name is cut to the intake's characters")
{
	Facts facts = Sample();
	facts.stage = std::string(5000, 'x');
	CHECK(Comment(facts, kBuild).size() == shared::kCommentCharacters);
}
