// SFxT's gems as Ember carries them (src/ember/SfxtGems): the table read from the exe, Capcom's presets, the game's own
// rules for a unit, the table's gem rule, and the seat's packing of two units; then a seat carrying them through the
// pick codec (SfxtPick ValidSeat) under each rule.

#include "ember/SfxtGems.hxx"
#include "ember/SfxtPick.hxx"
#include "ember/SfxtRoster.hxx"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstring>

using namespace sfxte;
using sf4e::selection::Pick;

namespace {

constexpr gems::Unit Unit(std::initializer_list<std::uint16_t> ids)
{
	gems::Unit unit = gems::kEmptyUnit;
	std::size_t at = 0;
	for (const std::uint16_t id : ids) unit[at++] = id;
	return unit;
}

// A seat of RYU and KEN with these choices and units, and its payload.
picks::SeatTeam Seat(gems::Choice point, const gems::Unit& pointUnit, gems::Choice partner, const gems::Unit& partnerUnit)
{
	picks::SeatTeam seat;
	seat.team.point = {roster::FighterIdOf("RYU"), 0, 0, point};
	seat.team.partner = {roster::FighterIdOf("KEN"), 0, 0, partner};
	seat.units = {pointUnit, partnerUnit};
	return seat;
}

bool Seated(const picks::SeatTeam& seat, gems::Rule rule)
{
	return picks::ValidSeat(picks::ToPick(seat.team), picks::ToPayload(seat), static_cast<std::uint8_t>(rule));
}

} // namespace

TEST_CASE("the gem table is the game's: ids in order, boosts and assists, costs of one to three slots")
{
	const auto all = gems::All();
	CHECK(all.size() == 265);
	CHECK(std::is_sorted(all.begin(), all.end(), [](const gems::GemRecord& a, const gems::GemRecord& b) { return a.id < b.id; }));
	for (const gems::GemRecord& gem : all) {
		CHECK(gem.slots >= 1);
		CHECK(gem.slots <= 3);
		CHECK(gems::Find(gem.id) == &gem);
	}
	const gems::GemRecord* first = gems::Find(1); // Immense Power Lv.1: Damage output +10% for 20 s after 5 normal moves
	REQUIRE(first);
	// The Gem Customize offers every gem its text table names; the 37 it does not, ids 306 to 344 but 309 and 310 (two
	// Vitality gems of the game's lists, numbers 161 and 181), are Challenge mode's, and hold every 99-second gem.
	CHECK(gems::InGemMenu(*first));
	CHECK(std::count_if(all.begin(), all.end(), [](const gems::GemRecord& gem) { return !gems::InGemMenu(gem); }) == 37);
	for (const gems::GemRecord& gem : all) {
		const bool challenge = gem.id >= 306 && gem.id <= 344 && gem.id != 309 && gem.id != 310;
		CHECK(gems::InGemMenu(gem) != challenge);
		if (gem.durationFrames == 5940) CHECK(challenge);
	}
	CHECK(first->kind == gems::GemKind::Boost);
	CHECK(first->durationFrames == 1200);
	CHECK(first->effects[0].magnitude == 100);
	CHECK(first->condition.count == 5);
	CHECK_FALSE(gems::Find(0));
	CHECK_FALSE(gems::Find(gems::kNoGem));
}

TEST_CASE("Capcom's presets are the fighter's two sample units, and the console guests have none")
{
	CHECK(gems::PresetUnit("RYU", 0) == Unit({1, 19}));
	CHECK(gems::PresetUnit("RYU", 1) == Unit({10, 204}));
	CHECK_FALSE(gems::PresetUnit("MGM", 0));
	CHECK_FALSE(gems::PresetUnit("RYU", 2));
	CHECK(gems::FixedUnit(gems::Choice::Preset2, "RYU") == Unit({10, 204}));
	CHECK_FALSE(gems::FixedUnit(gems::Choice::Own1, "RYU"));
	// The five tournament sets, the same for every fighter, each a unit the game's rules allow.
	REQUIRE(gems::StandardSets().size() == 5u);
	for (const gems::Unit& set : gems::StandardSets()) CHECK(gems::Check(set) == gems::UnitProblem::None);
	CHECK(gems::FixedUnit(gems::Choice::Standard4, "RYU") == Unit({19, 242, 138}));
	CHECK(gems::FixedUnit(gems::Choice::Standard4, "MGM") == Unit({19, 242, 138}));
	// Gems the list shows as 001 019 038: the Attack set.
	CHECK(gems::Find(12)->number == 19);
	CHECK(gems::Find(33)->number == 38);
}

TEST_CASE("a unit is checked by the game's own rules")
{
	CHECK(gems::Check(gems::kEmptyUnit) == gems::UnitProblem::None);
	CHECK(gems::Check(Unit({1, 19})) == gems::UnitProblem::None);
	CHECK(gems::Check({gems::kNoGem, 1, gems::kNoGem, gems::kNoGem, gems::kNoGem}) == gems::UnitProblem::NotPacked);
	CHECK(gems::Check(Unit({1, 9999})) == gems::UnitProblem::UnknownGem);
	CHECK(gems::Check(Unit({1, 1, 1})) == gems::UnitProblem::SameGemThrice);
	CHECK(gems::Check(Unit({1, 2, 3, 19})) == gems::UnitProblem::TooManyGems); // the game's units hold three
	CHECK(gems::Packed({gems::kNoGem, 1, gems::kNoGem, 19, gems::kNoGem}) == Unit({1, 19}));
	CHECK(gems::CostOf(Unit({1, 2, 3})) == 3);
	CHECK(gems::CostOf(Unit({1, 9999})) == 1); // an id the table lacks costs none
	// Slots past five: two gems of three slots each.
	std::vector<std::uint16_t> heavy;
	for (const gems::GemRecord& gem : gems::All())
		if (gem.slots == 3 && heavy.size() < 2) heavy.push_back(gem.id);
	REQUIRE(heavy.size() == 2);
	CHECK(gems::Check(Unit({heavy[0], heavy[1]})) == gems::UnitProblem::OverCost);
}

TEST_CASE("the table's rule says which choices a fighter may carry")
{
	using gems::Choice;
	using gems::Rule;
	CHECK(gems::Allows(Rule::Standard, Choice::None));
	CHECK_FALSE(gems::Allows(Rule::Standard, Choice::Preset1)); // Evo 2013: the tournament sets alone
	CHECK(gems::Allows(Rule::Standard, Choice::Standard3));
	CHECK_FALSE(gems::Allows(Rule::Standard, Choice::Own1));
	CHECK(gems::Allows(Rule::Casual, Choice::Own5));
	CHECK(gems::Allows(Rule::Off, Choice::None));
	CHECK_FALSE(gems::Allows(Rule::Off, Choice::Preset1));
	CHECK(gems::Allowed(Rule::Off, Choice::Preset2) == Choice::None);
	CHECK(static_cast<int>(Rule::Standard) == 0); // a table that never set it plays Standard
}

TEST_CASE("two units and the spare bits pack into twelve bytes and back; zeros are no gems; a place past the table is refused")
{
	const gems::UnitBlock block{{Unit({1, 19}), Unit({10, 204, 1})}, 0x2A};
	const gems::PackedBlock bytes = gems::Pack(block);
	CHECK(gems::Unpack(bytes) == block);
	const unsigned lastSix = bytes[11] >> 2u;
	CHECK(lastSix == 0x2Au); // the spare field is the block's last six bits
	const gems::PackedBlock zeros{};
	CHECK(gems::Unpack(zeros) == gems::UnitBlock{});
	CHECK(gems::Pack(gems::UnitBlock{}) == zeros);
	gems::PackedBlock spare = bytes;
	spare[11] ^= 0x80; // the spare field's last bit: the units stay as they were
	CHECK(gems::Unpack(spare) == gems::UnitBlock{block.units, 0x0A});
	gems::PackedBlock past{};
	past[0] = 0xFF;
	past[1] = 0x01; // place 511 - 1: past the table
	CHECK_FALSE(gems::Unpack(past));
	CHECK_FALSE(gems::Unpack(std::span<const std::uint8_t>(bytes.data(), 11)));
}

TEST_CASE("a seat's units must be what its choices give, under the table's rule")
{
	using gems::Choice;
	using gems::Rule;
	const picks::SeatTeam tournament = Seat(Choice::Standard2, Unit({64, 47, 46}), Choice::Standard5, Unit({1, 66, 218}));
	CHECK(Seated(tournament, Rule::Standard));
	CHECK(Seated(tournament, Rule::Casual));
	CHECK_FALSE(Seated(tournament, Rule::Off));
	const picks::SeatTeam presets = Seat(Choice::Preset1, Unit({1, 19}), Choice::None, gems::kEmptyUnit);
	CHECK_FALSE(Seated(presets, Rule::Standard));
	CHECK(Seated(presets, Rule::Casual));
	CHECK_FALSE(Seated(presets, Rule::Off));
	// A preset choice with other ids is refused anywhere.
	CHECK_FALSE(Seated(Seat(Choice::Preset1, Unit({1}), Choice::None, gems::kEmptyUnit), Rule::Casual));
	// A saved unit: any unit the game's rules allow, at a Casual table only.
	const picks::SeatTeam saved = Seat(Choice::None, gems::kEmptyUnit, Choice::Own3, Unit({1, 10}));
	CHECK(Seated(saved, Rule::Casual));
	CHECK_FALSE(Seated(saved, Rule::Standard));
	CHECK_FALSE(Seated(Seat(Choice::None, gems::kEmptyUnit, Choice::Own3, Unit({1, 1, 1})), Rule::Casual));
	// No gems carries an empty unit; a rule the game lacks is no rule.
	CHECK_FALSE(Seated(Seat(Choice::None, Unit({1}), Choice::None, gems::kEmptyUnit), Rule::Casual));
	CHECK_FALSE(picks::ValidSeat(picks::ToPick(presets.team), picks::ToPayload(presets), gems::kRules));
	// The units come back from the seat as sent.
	CHECK(picks::FromSeat(picks::ToPick(saved.team), picks::ToPayload(saved)) == saved);
	// Another member's board reads the units alone from the payload the room keeps for them; a short one carries none.
	CHECK(picks::UnitsIn(picks::ToPayload(tournament)) == tournament.units);
	const sf4e::selection::SeatPayload whole = picks::ToPayload(saved);
	sf4e::selection::SeatPayload palettes;
	REQUIRE(palettes.Assign(whole.data(), picks::kPaletteBytes));
	CHECK_FALSE(picks::UnitsIn(palettes));
	// A whole payload whose gem bytes do not read as units (an index past the table, stray bits) carries none either.
	std::array<std::uint8_t, picks::kPayloadBytes> bytes{};
	std::copy(whole.data(), whole.data() + picks::kPayloadBytes, bytes.begin());
	std::fill(bytes.begin() + picks::kPaletteBytes, bytes.end(), std::uint8_t{0xFF});
	sf4e::selection::SeatPayload garbled;
	REQUIRE(garbled.Assign(bytes.data(), bytes.size()));
	CHECK_FALSE(picks::UnitsIn(garbled));
}
