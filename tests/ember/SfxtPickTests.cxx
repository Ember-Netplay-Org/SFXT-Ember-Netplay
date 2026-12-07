// SFxT's roster and pick codec (src/ember/SfxtRoster, SfxtPick): lookups, the
// round trip of every team through the shared pick, what is rejected and how a
// pick is fitted, and the random team. Pure code: no game, no library but the
// pick header.
#include <doctest/doctest.h>

#include "ember/SfxtPick.hxx"
#include "ember/SfxtLook.hxx"
#include "ember/SfxtRoster.hxx"

#include <array>
#include <set>
#include <string>
#include <vector>

using namespace sfxte;
using namespace sfxte::picks;
using sf4e::selection::Pick;

namespace {

// The default gem rule, under which a team with no gems is always seated.
constexpr std::uint8_t kStandard = static_cast<std::uint8_t>(gems::Rule::Standard);

// A source of numbers that answers from a script, then 0.
struct Script {
	std::vector<unsigned> answers;
	std::vector<unsigned> bounds;
	size_t next = 0;
	Random Source()
	{
		return [this](unsigned bound) {
			bounds.push_back(bound);
			return next < answers.size() ? answers[next++] : 0u;
		};
	}
};

SfxtTeam Team(int point, int partner)
{
	SfxtTeam team;
	team.point.id = point;
	team.partner.id = partner;
	return team;
}

} // namespace

TEST_CASE("the roster is the game's: 55 fighters, 11 stages, one fingerprint")
{
	CHECK(roster::FighterCount() == 55);
	CHECK(roster::StageCount() == 11);
	CHECK(std::string(roster::Fingerprint()).rfind("sfxt-picks/", 0) == 0);
	CHECK(std::string(roster::SourceSha256()).size() == 64);
	CHECK(std::string(roster::Fingerprint()) == "sfxt-picks/" + std::string(roster::SourceSha256()).substr(0, 16));
}

TEST_CASE("fighters are found by id and by code, and every id has a distinct code and name")
{
	std::set<std::string> codes, names;
	int guests = 0;
	for (int id = 0; id < roster::FighterCount(); ++id) {
		const roster::Fighter* fighter = roster::FighterAt(id);
		REQUIRE(fighter);
		CHECK(roster::FighterIdOf(fighter->code) == id);
		CHECK(std::string(fighter->code).size() == 3);
		CHECK(fighter->costumes >= 1);
		CHECK(fighter->costumes <= roster::kMaxCostumes);
		CHECK(fighter->guest == (fighter->costumes == 1));
		guests += fighter->guest;
		codes.insert(fighter->code);
		names.insert(fighter->name);
	}
	CHECK(codes.size() == 55);
	CHECK(names.size() == 55);
	CHECK(guests == 5);
	CHECK(std::string(roster::FighterAt(0)->name) == "Ryu");
	CHECK(roster::FighterIdOf("KAZ") >= 0);
	CHECK(roster::FighterIdOf("ZZZ") == -1);
	CHECK(roster::FighterIdOf("") == -1);
	CHECK(roster::FighterIdOf(nullptr) == -1);
	CHECK(roster::FighterAt(-1) == nullptr);
	CHECK(roster::FighterAt(55) == nullptr);
}

TEST_CASE("stages are found by id and code, and every one is offered")
{
	for (int id = 0; id < roster::StageCount(); ++id) {
		const roster::Stage* stage = roster::StageAt(id);
		REQUIRE(stage);
		CHECK(roster::StageIdOf(stage->code) == id);
		CHECK(stage->floors >= 1);
	}
	CHECK(roster::StageIdOf("MSR") >= 0);
	CHECK(roster::StageAt(roster::StageIdOf("MSR"))->floors == 3);
	CHECK(roster::StageIdOf("nope") == -1);
	CHECK(roster::StageAt(roster::StageCount()) == nullptr);
}

TEST_CASE("a stage choice names a stage and its floors, all of them or a fixed one, and Versus refuses the rest")
{
	using roster::Floors;
	const int elevator = roster::StageIdOf("ELV"), mishima = roster::StageIdOf("MSR"), training = roster::StageIdOf("TRN");
	// All floors is the last slot; a fixed floor's slot is the floor; a one-floor stage has no fixed floor.
	CHECK(roster::StageChoice(elevator, Floors::All()) == elevator * roster::kFloorSlots + roster::kAllFloorsSlot);
	CHECK(roster::StageChoice(elevator, Floors::Fixed(0)) == -1);
	CHECK(roster::StageChoice(mishima, Floors::Fixed(2)) == mishima * roster::kFloorSlots + 2);
	CHECK(roster::StageChoice(mishima, Floors::Fixed(3)) == -1);
	CHECK(roster::StageChoice(mishima, Floors::Fixed(-1)) == -1);
	CHECK(roster::StageChoice(-1, Floors::All()) == -1);
	CHECK(roster::StageChoice(roster::StageCount(), Floors::All()) == -1);
	const auto fixed = roster::VersusStageOf(roster::StageChoice(mishima, Floors::Fixed(2)));
	REQUIRE(fixed);
	CHECK(fixed->stage == mishima);
	CHECK(fixed->floors == Floors::Fixed(2));
	CHECK(fixed->floors.StartingFloor() == 2);
	CHECK_FALSE(fixed->floors.Change());
	const auto all = roster::VersusStageOf(roster::StageChoice(mishima, Floors::All()));
	REQUIRE(all);
	CHECK(all->floors == Floors::All());
	CHECK(all->floors.StartingFloor() == 0);
	CHECK(all->floors.Change());
	CHECK_FALSE(roster::VersusStageOf(elevator * roster::kFloorSlots)); // a fixed floor 0 of a one-floor stage
	CHECK(roster::VersusStageOf(roster::StageChoice(training, Floors::All())).has_value());
	CHECK_FALSE(roster::VersusStageOf(-1));
	CHECK_FALSE(roster::VersusStageOf(std::int64_t(roster::StageCount()) * roster::kFloorSlots));
	CHECK_FALSE(roster::VersusStageOf(std::int64_t(1) << 40));
	int offered = 0;
	for (std::int64_t choice = 0; choice < std::int64_t(roster::StageCount()) * roster::kFloorSlots; ++choice)
		offered += roster::VersusStageOf(choice).has_value();
	CHECK(offered == 18); // eleven stages on all floors, and the fixed floors of JUR (2), HFP (2) and MSR (3)
}

TEST_CASE("the default team is valid and maps to the default pick")
{
	const SfxtTeam team;
	CHECK(ValidTeam(team));
	const Pick pick = ToPick(team);
	CHECK(pick.fighter == 0);
	CHECK(pick.ultra == 1);
	CHECK(pick.edition == kEdition);
	CHECK(pick.size == 0);
	CHECK(ValidPick(pick));
}

TEST_CASE("the pick fields carry the team as the mapping table says")
{
	SfxtTeam team;
	team.point = {7, 2, 4};
	team.partner = {30, 1, 3, gems::Choice::Own2};
	team.point.gems = gems::Choice::Preset1;
	const Pick pick = ToPick(team);
	CHECK(pick.fighter == 7);
	CHECK(pick.costume == 2);
	CHECK(pick.color == 4);
	CHECK(pick.ultra == 30);
	CHECK(pick.personalAction == 1);
	CHECK(pick.winQuote == 3);
	CHECK(pick.handicap == (static_cast<int>(gems::Choice::Preset1) | static_cast<int>(gems::Choice::Own2) << 4));
	CHECK(FromPick(pick) == team);
}

TEST_CASE("every valid team of the roster round-trips through the pick")
{
	int teams = 0;
	for (int point = 0; point < roster::FighterCount(); ++point)
		for (int partner = 0; partner < roster::FighterCount(); ++partner) {
			if (point == partner) continue;
			SfxtTeam team = Team(point, partner);
			team.point.costume = roster::FighterAt(point)->costumes - 1;
			team.partner.costume = roster::FighterAt(partner)->costumes - 1;
			team.point.colour = (point * 7) % looks::kColourChoices;
			team.partner.colour = looks::kColourChoices - 1 - (partner * 5) % looks::kColourChoices;
			REQUIRE(ValidTeam(team));
			const Pick pick = ToPick(team);
			REQUIRE(ValidPick(pick));
			REQUIRE(FromPick(pick) == team);
			Pick fitted = pick;
			REQUIRE_FALSE(FitPick(fitted));
			++teams;
		}
	CHECK(teams == 55 * 54);
}

TEST_CASE("every costume and colour of every fighter is valid, and the next one is not")
{
	for (int id = 0; id < roster::FighterCount(); ++id) {
		const int costumes = roster::FighterAt(id)->costumes;
		CHECK(ValidFighter({id, costumes - 1, looks::kColourChoices - 1}));
		CHECK_FALSE(ValidFighter({id, costumes, 0}));
		CHECK_FALSE(ValidFighter({id, 0, looks::kColourChoices}));
		CHECK_FALSE(ValidFighter({id, -1, 0}));
		CHECK_FALSE(ValidFighter({id, 0, -1}));
	}
	CHECK_FALSE(ValidFighter({-1, 0, 0}));
	CHECK_FALSE(ValidFighter({roster::FighterCount(), 0, 0}));
}

TEST_CASE("a team with one fighter twice, or a gem choice the codec lacks, is not valid")
{
	CHECK_FALSE(ValidTeam(Team(4, 4)));
	SfxtTeam unknown = Team(4, 5);
	unknown.partner.gems = static_cast<gems::Choice>(gems::kChoices);
	CHECK_FALSE(ValidTeam(unknown));
	CHECK_FALSE(ValidTeam(Team(4, roster::FighterCount())));
	CHECK_FALSE(ValidTeam(Team(-1, 5)));
}

TEST_CASE("a pick with another edition or size, or numbers the game lacks, is not valid")
{
	const Pick good = ToPick(Team(2, 9));
	REQUIRE(ValidPick(good));
	Pick pick = good;
	pick.edition = 0;
	CHECK_FALSE(ValidPick(pick));
	pick = good;
	pick.size = 1;
	CHECK_FALSE(ValidPick(pick));
	pick = good;
	pick.color = 1000;
	CHECK_FALSE(ValidPick(pick));
	pick = good;
	pick.winQuote = -3;
	CHECK_FALSE(ValidPick(pick));
	pick = good;
	pick.ultra = 255;
	CHECK_FALSE(ValidPick(pick));
	pick = good;
	pick.handicap = gems::kChoices; // the point's nibble names no choice
	CHECK_FALSE(ValidPick(pick));
	pick = good;
	pick.handicap = 256;
	CHECK_FALSE(ValidPick(pick));
}

TEST_CASE("fitting a team repairs each part and leaves a valid team alone")
{
	SfxtTeam team = Team(3, 8);
	team.point.costume = 1;
	team.point.colour = 3;
	CHECK(Fitted(team) == team);

	SfxtTeam bad = Team(999, -4);
	bad.point.costume = 5;
	bad.point.gems = static_cast<gems::Choice>(15);
	CHECK(Fitted(bad) == Team(0, 1)); // unknown fighters become the first, the partner then differs

	SfxtTeam looks = Team(3, 8);
	looks.point.costume = roster::FighterAt(3)->costumes;
	looks.point.colour = looks::kColourChoices;
	looks.partner.costume = -1;
	looks.partner.colour = -1;
	CHECK(Fitted(looks) == Team(3, 8)); // costume and colour go back to the first

	CHECK(Fitted(Team(12, 12)) == Team(12, 13));
	const int last = roster::FighterCount() - 1;
	CHECK(Fitted(Team(last, last)) == Team(last, 0));
	SfxtTeam twin = Team(6, 6);
	twin.partner.costume = 2;
	twin.partner.colour = 30;
	CHECK(Fitted(twin) == Team(6, 7)); // a new partner brings no look of the old one
}

TEST_CASE("a guest keeps no costume the game does not give it")
{
	const int guest = roster::FighterIdOf("PCM");
	REQUIRE(guest >= 0);
	REQUIRE(roster::FighterAt(guest)->guest);
	SfxtTeam team = Team(0, guest);
	team.partner.costume = 2;
	CHECK_FALSE(ValidTeam(team));
	CHECK(Fitted(team).partner.costume == 0);
}

TEST_CASE("fitting a pick reports a change, sets the fixed fields and is repeatable")
{
	Pick pick = ToPick(Team(5, 9));
	CHECK_FALSE(FitPick(pick));

	pick.edition = 3;
	pick.size = 1;
	CHECK(FitPick(pick));
	CHECK(pick.edition == kEdition);
	CHECK(pick.size == 0);
	CHECK(ValidPick(pick));

	Pick wild;
	wild.fighter = 300;
	wild.costume = 77;
	wild.color = -1;
	wild.ultra = 300;
	wild.personalAction = 9;
	wild.winQuote = 99999;
	wild.handicap = 12;
	CHECK(FitPick(wild));
	CHECK(ValidPick(wild));
	Pick again = wild;
	CHECK_FALSE(FitPick(again));
	CHECK(again.fighter == wild.fighter);
	CHECK(again.ultra == wild.ultra);
}

TEST_CASE("the library's default pick is not a team until it is fitted")
{
	Pick pick;
	CHECK_FALSE(ValidPick(pick)); // point and partner are both fighter 0
	CHECK(FitPick(pick));
	CHECK(pick.fighter == 0);
	CHECK(pick.ultra == 1);
}

TEST_CASE("a random team asks the source in a fixed order and is always valid")
{
	Script script;
	// point id 4, costume 2, colour 3; the partner is the 4th of the other fighters (3), costume 1, colour 4.
	script.answers = {4, 2, 3, 3, 1, 4};
	const SfxtTeam team = RandomTeam(script.Source());
	CHECK(team.point == SfxtFighter{4, 2, 3});
	CHECK(team.partner == SfxtFighter{3, 1, 4});
	CHECK(team.point.gems == gems::Choice::None);
	CHECK(team.partner.gems == gems::Choice::None);
	CHECK(script.bounds == std::vector<unsigned>{55, unsigned(roster::FighterAt(4)->costumes), unsigned(looks::kColourChoices), 54,
		unsigned(roster::FighterAt(3)->costumes), unsigned(looks::kColourChoices)});

	Script skip;
	skip.answers = {4, 0, 0, 4, 0, 0}; // the fifth of the others is fighter 5, past the point
	CHECK(RandomTeam(skip.Source()).partner.id == 5);
}

TEST_CASE("every answer of the source gives a valid team, and a wild answer is reduced")
{
	for (unsigned a = 0; a < 55; ++a)
		for (unsigned b = 0; b < 54; ++b) {
			Script script;
			script.answers = {a, 1, 2, b, 1, 2};
			const SfxtTeam team = RandomTeam(script.Source());
			REQUIRE(ValidTeam(team));
			REQUIRE(team.point.id == int(a));
		}
	Script wild;
	wild.answers = {4000000000u, 4000000001u, 4000000002u, 4000000003u, 4000000004u, 4000000005u};
	CHECK(ValidTeam(RandomTeam(wild.Source())));
}

TEST_CASE("a colour choice is the game's: own, second, three custom slots")
{
	using looks::Colour;
	CHECK(looks::kColourChoices == 5);
	CHECK(looks::ColourFileOf(static_cast<int>(Colour::Own)) == 0);
	CHECK(looks::ColourFileOf(static_cast<int>(Colour::Second)) == 1);
	for (int slot = 0; slot < looks::kCustomSlots; ++slot) {
		CHECK(looks::CustomSlotOf(looks::CustomColour(slot)) == slot);
		CHECK(looks::ColourFileOf(looks::CustomColour(slot)) == 0);
	}
	CHECK_FALSE(looks::CustomSlotOf(0));
	CHECK_FALSE(looks::CustomSlotOf(1));
	CHECK_FALSE(looks::CustomSlotOf(5));
	CHECK(std::string(roster::CostumeName(0)) == "Original");
	CHECK(std::string(roster::CostumeName(1)) == "Swap");
	CHECK(std::string(roster::CostumeName(2)) == "Alternate");
	CHECK(std::string(roster::CostumeName(3)) == "?");
	CHECK(looks::ColourName(0) == "Own colours");
	CHECK(looks::ColourName(1) == "Second colours");
	CHECK(looks::ColourName(4) == "Custom 3");
}

TEST_CASE("a team's palettes travel as twenty payload bytes beside the pick, point first")
{
	SeatTeam seat{Team(4, 9), {}};
	seat.team.point.colour = looks::CustomColour(0);
	seat.team.partner.colour = looks::CustomColour(2);
	seat.palettes[0] = {0, 1, 2, 3, 4, 5, 6, 7, 62, 63};
	seat.palettes[1] = {9, 9, 9, 9, 9, 9, 9, 9, 9, 9};
	const sf4e::selection::SeatPayload payload = ToPayload(seat);
	REQUIRE(payload.size() == kPayloadBytes);
	CHECK(payload[0] == 0);
	CHECK(payload[9] == 63);
	CHECK(payload[10] == 9);
	const Pick pick = ToPick(seat.team);
	CHECK(ValidSeat(pick, payload, kStandard));
	CHECK(FromSeat(pick, payload) == seat);
}

TEST_CASE("a team's voices travel in the payload's gem block, point first, and 3 is refused")
{
	SeatTeam seat{Team(4, 9), {}};
	seat.team.point.colour = looks::CustomColour(0);
	seat.palettes[0] = {0, 1, 2, 3, 4, 5, 6, 7, 62, 63};
	seat.voices = {sfxt::game::Voice::Japanese, sfxt::game::Voice::English};
	const sf4e::selection::SeatPayload payload = ToPayload(seat);
	REQUIRE(payload.size() == kPayloadBytes); // the voices ride the gem block's spare bits: the size stays the library's most
	const Pick pick = ToPick(seat.team);
	CHECK(ValidSeat(pick, payload, kStandard));
	CHECK(FromSeat(pick, payload) == seat);
	CHECK(FromSeat(pick, payload).voices[0] == sfxt::game::Voice::Japanese);
	CHECK(FromSeat(pick, payload).voices[1] == sfxt::game::Voice::English);
	// A value the game does not use is refused, and a reader that is not ValidSeat keeps the palettes and gems.
	SeatTeam bad = seat;
	bad.voices[0] = static_cast<sfxt::game::Voice>(3);
	const sf4e::selection::SeatPayload strange = ToPayload(bad);
	CHECK_FALSE(ValidSeat(pick, strange, kStandard));
	const SeatTeam read = FromSeat(pick, strange);
	CHECK(read.voices[0] == sfxt::game::Voice::Default);
	CHECK(read.voices[1] == sfxt::game::Voice::English);
	CHECK(read.palettes == seat.palettes);
	CHECK(read.units == seat.units);
}

TEST_CASE("a seat's payload is the same bytes on every copy: the palettes, the units' slots, the voices after them")
{
	// Replays and the other member's copy read these bytes: the layout may never move.
	SeatTeam seat{Team(4, 9), {}};
	seat.palettes[0] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
	seat.palettes[1] = {63, 63, 63, 63, 63, 63, 63, 63, 63, 63};
	seat.units[0] = {1, gems::kNoGem, gems::kNoGem, gems::kNoGem, gems::kNoGem};   // gem 1: place 0, slot 0 holds 1
	seat.units[1] = {gems::kNoGem, gems::kNoGem, gems::kNoGem, gems::kNoGem, 559}; // gem 559: place 261, slot 9 holds 262
	seat.voices = {sfxt::game::Voice::Japanese, sfxt::game::Voice::English};
	const sf4e::selection::SeatPayload payload = ToPayload(seat);
	const std::array<std::uint8_t, kPayloadBytes> expected{
		0, 1, 2, 3, 4, 5, 6, 7, 8, 9,              // the point's palette
		63, 63, 63, 63, 63, 63, 63, 63, 63, 63,    // the partner's
		0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0,           // bits 0-8: slot 0 = 1
		0x0C,                                      // bits 80-87: slot 9 (bits 81-89) = 262 = 0x106, its bits 1 and 2
		0x26};                                     // bits 88-95: slot 9's bit 8; voices at 90 (Japanese 1), 92 (English 2)
	REQUIRE(payload.size() == kPayloadBytes);
	for (std::size_t i = 0; i < kPayloadBytes; ++i) CHECK_MESSAGE(payload[i] == expected[i], "byte ", i);
	CHECK(FromSeat(ToPick(seat.team), payload) == seat);
	CHECK(UnitsIn(payload) == seat.units);
}

TEST_CASE("a seat is refused when its payload is not the team's palettes")
{
	SeatTeam seat{Team(4, 9), {}};
	seat.team.point.colour = looks::CustomColour(1);
	seat.palettes[0] = {4, 4, 4, 4, 4, 4, 4, 4, 4, 4};
	const Pick pick = ToPick(seat.team);
	CHECK(ValidSeat(pick, ToPayload(seat), kStandard));
	CHECK_FALSE(ValidSeat(pick, sf4e::selection::SeatPayload{}, kStandard));
	std::array<std::uint8_t, kPayloadBytes> bytes{};
	sf4e::selection::SeatPayload short19;
	short19.Assign(bytes.data(), kPayloadBytes - 1);
	CHECK_FALSE(ValidSeat(pick, short19, kStandard));
	bytes[3] = 64; // beyond the save's bound
	sf4e::selection::SeatPayload high;
	high.Assign(bytes.data(), bytes.size());
	CHECK_FALSE(ValidSeat(pick, high, kStandard));
	bytes.fill(0);
	bytes[12] = 5; // the partner wears its own colours: it carries no ids
	sf4e::selection::SeatPayload stray;
	stray.Assign(bytes.data(), bytes.size());
	CHECK_FALSE(ValidSeat(pick, stray, kStandard));
	// All zero is a valid custom colour too: a slot never edited is the costume's own colours.
	bytes.fill(0);
	sf4e::selection::SeatPayload zero;
	zero.Assign(bytes.data(), bytes.size());
	CHECK(ValidSeat(pick, zero, kStandard));
	// A pick the codec refuses is refused with any payload.
	Pick twin = pick;
	twin.ultra = twin.fighter;
	CHECK_FALSE(ValidSeat(twin, zero, kStandard));
}
