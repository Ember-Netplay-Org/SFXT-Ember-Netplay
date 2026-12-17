// A room's match as the game's Versus launch (src/ember/RoomLaunch.hxx): both teams through the pick codec with each
// seat's payload (the custom colours), the stage choice through the roster, the room's rules and seed; what the game
// cannot play is refused with the runtime's reason; the same room data is the same launch on every machine.

#include "ember/RoomLaunch.hxx"

#include "ember/SfxtGems.hxx"
#include "ember/SfxtLook.hxx"
#include "ember/SfxtPick.hxx"
#include "ember/SfxtRoster.hxx"

#include <cstdio>
#include <cstring>
#include <source_location>
#include <string>
#include <variant>

#include "test_support.hxx"

using namespace sfxte;

namespace {

using looks::Colour;
constexpr looks::Palette kRedHead{4, 4, 2, 3, 0, 1, 63, 0, 0, 0};
constexpr looks::Palette kBlueJin{5, 5, 5, 5, 5, 5, 5, 5, 5, 5};

RoomMatch Match() {
	picks::SeatTeam p1;
	p1.team.point = {roster::FighterIdOf("RYU"), 1, static_cast<int>(Colour::Custom1)};
	p1.team.partner = {roster::FighterIdOf("MGM"), 0, static_cast<int>(Colour::Own)}; // a console guest
	p1.palettes = {kRedHead, looks::Palette{}};
	p1.voices = {sfxt::game::Voice::Japanese, sfxt::game::Voice::English};
	picks::SeatTeam p2;
	p2.team.point = {roster::FighterIdOf("KAZ"), 2, static_cast<int>(Colour::Second)};
	p2.team.partner = {roster::FighterIdOf("JIN"), 0, static_cast<int>(Colour::Custom3)};
	p2.palettes = {looks::Palette{}, kBlueJin};
	p2.voices = {sfxt::game::Voice::English, sfxt::game::Voice::Default};
	RoomMatch match;
	match.picks = {picks::ToPick(p1.team), picks::ToPick(p2.team)};
	match.payloads = {picks::ToPayload(p1), picks::ToPayload(p2)};
	match.stage = roster::StageChoice(roster::StageIdOf("MSR"), roster::Floors::Fixed(2));
	match.rounds = 1;
	match.roundSeconds = 30;
	match.seed = 0xC0FFEE;
	return match;
}

std::string Text(const std::array<char, 4>& code) {
	return code.data();
}

sfxt::game::BattleLaunch LaunchOf(const RoomLaunch& result) {
	CHECK(std::holds_alternative<sfxt::game::BattleLaunch>(result));
	const auto* launch = std::get_if<sfxt::game::BattleLaunch>(&result);
	return launch ? *launch : sfxt::game::BattleLaunch{};
}

// A custom colour is colour file 1 (0 counted from 0) with the slot's ten ids, the second colours file 2 with none, the
// costume's own file 1 with none: what the game's own select sends.
void TheRoomsMatchIsTheLaunch() {
	const sfxt::game::BattleLaunch launch = LaunchOf(BattleLaunchFromRoom(Match()));
	CHECK_EQ(Text(launch.teams[0].point.code), std::string("RYU"));
	CHECK_EQ(launch.teams[0].point.costume, 1); // still counted from 0: VersusLaunch adds the game's 1
	CHECK_EQ(launch.teams[0].point.colour, 0);
	CHECK(launch.teams[0].point.palette == kRedHead);
	CHECK_EQ(launch.teams[0].partner.colour, 0);
	CHECK(launch.teams[0].partner.palette == looks::Palette{});
	CHECK_EQ(Text(launch.teams[0].partner.code), std::string("MGM"));
	CHECK_EQ(Text(launch.teams[1].point.code), std::string("KAZ"));
	CHECK_EQ(launch.teams[1].point.costume, 2);
	CHECK_EQ(launch.teams[1].point.colour, 1);
	CHECK(launch.teams[1].point.palette == looks::Palette{});
	CHECK_EQ(Text(launch.teams[1].partner.code), std::string("JIN"));
	CHECK_EQ(launch.teams[1].partner.colour, 0);
	CHECK(launch.teams[1].partner.palette == kBlueJin);
	// Each seat's voices ride with its pick: the point's then the partner's, both sides.
	CHECK(launch.teams[0].point.voice == sfxt::game::Voice::Japanese);
	CHECK(launch.teams[0].partner.voice == sfxt::game::Voice::English);
	CHECK(launch.teams[1].point.voice == sfxt::game::Voice::English);
	CHECK(launch.teams[1].partner.voice == sfxt::game::Voice::Default);
	CHECK_EQ(Text(launch.stage), std::string("MSR"));
	CHECK(launch.floors == sfxt::game::Floors::Fixed(2)); // a fixed floor, as the game's own select leaves the gate
	CHECK_EQ(launch.rounds, 1);
	CHECK_EQ(launch.roundSeconds, 30);
	CHECK_EQ(launch.seed, 0xC0FFEEu);
}

bool SameFighter(const sfxt::game::LaunchFighter& a, const sfxt::game::LaunchFighter& b) {
	return a.code == b.code && a.costume == b.costume && a.colour == b.colour && a.palette == b.palette && a.voice == b.voice;
}

bool SameLaunch(const sfxt::game::BattleLaunch& a, const sfxt::game::BattleLaunch& b) {
	for (std::size_t side = 0; side < 2; ++side)
		if (!SameFighter(a.teams[side].point, b.teams[side].point) || !SameFighter(a.teams[side].partner, b.teams[side].partner))
			return false;
	return a.stage == b.stage && a.floors == b.floors && a.rounds == b.rounds && a.roundSeconds == b.roundSeconds && a.seed == b.seed &&
		a.bgm == b.bgm;
}

// Two machines hold the same room data (each seat's pick and payload as its owner sent it) and build the same launch:
// the launch reads nothing but that data, so what either machine's save holds cannot enter it. Seat 2's own copy and
// seat 1's copy, built in either order, agree to the byte.
void TheSameRoomDataIsTheSameLaunchOnEveryMachine() {
	const RoomMatch onSeat1 = Match(), onSeat2 = Match();
	const sfxt::game::BattleLaunch a = LaunchOf(BattleLaunchFromRoom(onSeat1));
	const sfxt::game::BattleLaunch b = LaunchOf(BattleLaunchFromRoom(onSeat2));
	CHECK(SameLaunch(a, b));
	// A different payload is a different launch: the palettes are part of the match.
	RoomMatch other = Match();
	picks::SeatTeam p1 = picks::FromSeat(other.picks[0], other.payloads[0]);
	p1.palettes[0][9] = 7;
	other.payloads[0] = picks::ToPayload(p1);
	CHECK(!SameLaunch(a, LaunchOf(BattleLaunchFromRoom(other))));
}

ember::game::EntryRefusal Refusal(const RoomMatch& match, std::source_location at = std::source_location::current()) {
	const RoomLaunch result = BattleLaunchFromRoom(match);
	if (!std::holds_alternative<LaunchRefused>(result)) std::printf("launched, not refused: the case at line %u\n", at.line());
	CHECK(std::holds_alternative<LaunchRefused>(result));
	const auto* refused = std::get_if<LaunchRefused>(&result);
	return refused ? refused->reason : ember::game::EntryRefusal::StageNotInstalled;
}

void WhatTheGameCannotPlayIsRefused() {
	RoomMatch match = Match();
	match.picks[1].ultra = match.picks[1].fighter; // one fighter twice on a team
	CHECK(Refusal(match) == ember::game::EntryRefusal::UnsupportedMatch);
	match = Match();
	match.stage = -1; // P1 sent no stage
	CHECK(Refusal(match) == ember::game::EntryRefusal::UnsupportedStage);
	match = Match();
	match.rounds = 2;
	CHECK(Refusal(match) == ember::game::EntryRefusal::UnsupportedMatch);
	match = Match();
	match.roundSeconds = 45;
	CHECK(Refusal(match) == ember::game::EntryRefusal::UnsupportedMatch);
}

// Standard is the default rule: a seat on Standard4 (Pandora) launches that tournament set, the same on every fighter and
// for any fighter's code; a Capcom preset is refused there (presets are a Casual table's).
void AStandardPickLaunchesTheTournamentSet() {
	picks::SeatTeam p1;
	p1.team.point = {roster::FighterIdOf("RYU"), 0, 0, gems::Choice::Standard4};
	p1.team.partner = {roster::FighterIdOf("KEN"), 0, 0, gems::Choice::Standard4};
	p1.units = {*gems::FixedUnit(gems::Choice::Standard4, "RYU"), *gems::FixedUnit(gems::Choice::Standard4, "KEN")};
	RoomMatch match = Match();
	match.gameRule = static_cast<std::uint8_t>(gems::Rule::Standard);
	match.picks[0] = picks::ToPick(p1.team);
	match.payloads[0] = picks::ToPayload(p1);
	const sfxt::game::BattleLaunch launch = LaunchOf(BattleLaunchFromRoom(match));
	CHECK(launch.teams[0].point.gems == *gems::FixedUnit(gems::Choice::Standard4, "RYU"));
	CHECK(launch.teams[0].partner.gems == launch.teams[0].point.gems);
	CHECK(launch.teams[0].point.gems != sfxt::game::kNoGems);
	CHECK(launch.teams[1].point.gems == sfxt::game::kNoGems); // the other seat chose none
	picks::SeatTeam preset = p1;
	preset.team.point.gems = gems::Choice::Preset1;
	preset.units[0] = *gems::PresetUnit("RYU", 0);
	match.picks[0] = picks::ToPick(preset.team);
	match.payloads[0] = picks::ToPayload(preset);
	CHECK(Refusal(match) == ember::game::EntryRefusal::UnsupportedMatch);
}

// A seat whose pick carries a preset (a Casual table) launches that fighter's Capcom preset in the chara info's five slots: set 1 or set 2
// of the game's own table, three gems a set and the rest empty. A fighter whose choice is None launches no gems. The two
// machines build the same slots, and a unit that is not the choice's own is refused (a seat cannot carry other gems).
void APresetPickLaunchesTheCapcomPreset() {
	const auto casual = static_cast<std::uint8_t>(gems::Rule::Casual); // Capcom's presets are a Casual table's
	picks::SeatTeam p1;
	p1.team.point = {roster::FighterIdOf("RYU"), 0, 0, gems::Choice::Preset1};
	p1.team.partner = {roster::FighterIdOf("KEN"), 0, 0, gems::Choice::Preset2};
	p1.units = {*gems::PresetUnit("RYU", 0), *gems::PresetUnit("KEN", 1)};
	picks::SeatTeam p2;
	p2.team.point = {roster::FighterIdOf("GUL"), 0, 0, gems::Choice::Preset2};
	p2.team.partner = {roster::FighterIdOf("DSM"), 0, 0, gems::Choice::None};
	p2.units = {*gems::PresetUnit("GUL", 1), gems::kEmptyUnit};
	RoomMatch match = Match();
	match.gameRule = casual;
	match.picks = {picks::ToPick(p1.team), picks::ToPick(p2.team)};
	match.payloads = {picks::ToPayload(p1), picks::ToPayload(p2)};
	const sfxt::game::BattleLaunch launch = LaunchOf(BattleLaunchFromRoom(match));
	// The game's table: Ryu's samples {1, 19, -} and {10, 204, -}, Ken's {6, 28, -} and {131, 206, -}, Guile's {117, 138, -}
	// and {10, 204, -}.
	constexpr sfxt::game::Gems kRyuSet1{1, 19, 0xFFFF, 0xFFFF, 0xFFFF}, kKenSet2{131, 206, 0xFFFF, 0xFFFF, 0xFFFF},
		kGuileSet2{10, 204, 0xFFFF, 0xFFFF, 0xFFFF};
	CHECK(launch.teams[0].point.gems == kRyuSet1);
	CHECK(launch.teams[0].partner.gems == kKenSet2);
	CHECK(launch.teams[1].point.gems == kGuileSet2);
	CHECK(launch.teams[1].partner.gems == sfxt::game::kNoGems);
	CHECK(launch.teams[0].point.gems == *gems::PresetUnit("RYU", 0));
	CHECK(launch.teams[0].partner.gems == *gems::PresetUnit("KEN", 1));
	CHECK(launch.teams[1].point.gems == *gems::PresetUnit("GUL", 1));
	// Another machine holding the same room data launches the same slots.
	const sfxt::game::BattleLaunch again = LaunchOf(BattleLaunchFromRoom(match));
	for (std::size_t side = 0; side < 2; ++side) {
		CHECK(again.teams[side].point.gems == launch.teams[side].point.gems);
		CHECK(again.teams[side].partner.gems == launch.teams[side].partner.gems);
	}
	// A seat with no choice launches no gems, whatever the other seat holds.
	picks::SeatTeam none = p1;
	none.team.point.gems = none.team.partner.gems = gems::Choice::None;
	none.units = gems::kNoUnits;
	match.picks[0] = picks::ToPick(none.team);
	match.payloads[0] = picks::ToPayload(none);
	const sfxt::game::BattleLaunch bare = LaunchOf(BattleLaunchFromRoom(match));
	CHECK(bare.teams[0].point.gems == sfxt::game::kNoGems);
	CHECK(bare.teams[0].partner.gems == sfxt::game::kNoGems);
	CHECK(bare.teams[1].point.gems == kGuileSet2);
	// Gems the choice does not name are not the preset: the seat is refused.
	picks::SeatTeam other = p1;
	other.units[0] = *gems::PresetUnit("RYU", 1); // Preset1 is chosen
	match.picks[0] = picks::ToPick(other.team);
	match.payloads[0] = picks::ToPayload(other);
	CHECK(Refusal(match) == ember::game::EntryRefusal::UnsupportedMatch);
}

// A seat's payload that is not the team's palettes is refused with its pick: the wrong size, an id the save cannot
// hold, or ids beside a colour that takes none.
void APayloadTheTeamCannotCarryIsRefused() {
	RoomMatch match = Match();
	match.payloads[1] = {};
	CHECK(Refusal(match) == ember::game::EntryRefusal::UnsupportedMatch);
	match = Match();
	// The palettes alone, as a client without gems sends them: a payload is the whole record (it fills the library's
	// most, so none is longer).
	static_assert(picks::kPayloadBytes == sf4e::selection::MaxSeatPayloadBytes);
	const auto whole = match.payloads[0];
	CHECK(match.payloads[0].Assign(whole.data(), picks::kPaletteBytes));
	CHECK(Refusal(match) == ember::game::EntryRefusal::UnsupportedMatch);
	match = Match();
	picks::SeatTeam p1 = picks::FromSeat(match.picks[0], match.payloads[0]);
	p1.palettes[0][2] = looks::kMaxPaletteId + 1;
	match.payloads[0] = picks::ToPayload(p1);
	CHECK(Refusal(match) == ember::game::EntryRefusal::UnsupportedMatch);
	match = Match();
	picks::SeatTeam p2 = picks::FromSeat(match.picks[1], match.payloads[1]);
	p2.palettes[0][0] = 4; // KAZ wears the second colours: no ids
	match.payloads[1] = picks::ToPayload(p2);
	CHECK(Refusal(match) == ember::game::EntryRefusal::UnsupportedMatch);
}

// Every fighter, costume and colour choice the roster offers becomes a look the game draws: a colour file it has (1 or
// 2) and a block the game's own select would send (docs/design/EMBER_COSTUMES.md).
void EveryOfferedLookIsOneTheGameDraws() {
	int count = 0;
	for (int id = 0; id < roster::FighterCount(); ++id)
		for (int costume = 0; costume < roster::FighterAt(id)->costumes; ++costume)
			for (int colour = 0; colour < looks::kColourChoices; ++colour) {
				RoomMatch match = Match();
				picks::SeatTeam seat = picks::FromSeat(match.picks[0], match.payloads[0]);
				const bool custom = looks::CustomSlotOf(colour).has_value();
				seat.team.point = {id, costume, colour};
				seat.palettes[0] = custom ? kRedHead : looks::Palette{};
				if (seat.team.partner.id == id) seat.team.partner.id = (id + 1) % roster::FighterCount();
				match.picks[0] = picks::ToPick(seat.team);
				match.payloads[0] = picks::ToPayload(seat);
				const sfxt::game::LaunchFighter look = LaunchOf(BattleLaunchFromRoom(match)).teams[0].point;
				CHECK_EQ(look.costume, costume);
				CHECK_EQ(look.colour, colour == static_cast<int>(Colour::Second) ? 1 : 0);
				CHECK(look.palette == (custom ? kRedHead : looks::Palette{}));
				++count;
			}
	// 55 fighters: 50 with 3 costumes, the 5 guests with 1 (const.lua), each with 5 colour choices.
	CHECK_EQ(count, (50 * 3 + 5 * 1) * looks::kColourChoices);
}

// A colour or costume the roster does not offer is not a launch: the room's pick is refused.
void ALookTheRosterLacksIsRefused() {
	for (const int colour : {-1, looks::kColourChoices, 1000}) {
		RoomMatch match = Match();
		picks::SfxtTeam team = picks::FromPick(match.picks[0]);
		team.point.colour = colour;
		match.picks[0] = picks::ToPick(team);
		CHECK(Refusal(match) == ember::game::EntryRefusal::UnsupportedMatch);
	}
	RoomMatch match = Match();
	picks::SfxtTeam team = picks::FromPick(match.picks[0]);
	team.partner.costume = 1; // the console guest has the one costume
	match.picks[0] = picks::ToPick(team);
	CHECK(Refusal(match) == ember::game::EntryRefusal::UnsupportedMatch);
}

// A table of pairs (docs/design/EMBER_2V2.md 2.2): four picks in the room's order (P1, P2, then each side's partner);
// each side's team is its lead's point, then its partner's point, each in its own pick's costume and colours. The partner
// fields of the four picks are not played.
void ATableOfPairsLaunchesEachMembersPoint() {
	RoomMatch match = Match();
	picks::SeatTeam partner0;
	partner0.team.point = {roster::FighterIdOf("CNL"), 0, static_cast<int>(Colour::Custom2)};
	partner0.team.partner = {roster::FighterIdOf("RYU"), 0, static_cast<int>(Colour::Own)};
	partner0.palettes = {kBlueJin, looks::Palette{}};
	picks::SeatTeam partner1;
	partner1.team.point = {roster::FighterIdOf("NIN"), 1, static_cast<int>(Colour::Second)};
	partner1.team.partner = {roster::FighterIdOf("KAZ"), 0, static_cast<int>(Colour::Own)};
	match.fighters = 4;
	match.pairPlay = sf4e::room::PairPlay::Tag;
	match.picks[2] = picks::ToPick(partner0.team);
	match.picks[3] = picks::ToPick(partner1.team);
	match.payloads[2] = picks::ToPayload(partner0);
	match.payloads[3] = picks::ToPayload(partner1);
	const sfxt::game::BattleLaunch launch = LaunchOf(BattleLaunchFromRoom(match));
	CHECK(launch.lineup == sfxt::game::Lineup::Tag);
	CHECK_EQ(Text(launch.teams[0].point.code), std::string("RYU"));
	CHECK(launch.teams[0].point.palette == kRedHead);
	CHECK_EQ(Text(launch.teams[0].partner.code), std::string("CNL"));
	CHECK(launch.teams[0].partner.palette == kBlueJin);
	CHECK_EQ(Text(launch.teams[1].point.code), std::string("KAZ"));
	CHECK_EQ(Text(launch.teams[1].partner.code), std::string("NIN"));
	CHECK_EQ(launch.teams[1].partner.costume, 1);
	CHECK_EQ(launch.teams[1].partner.colour, 1);
	// A partner's pick the game cannot play refuses the match, as a lead's does.
	match.payloads[3] = {};
	CHECK(Refusal(match) == ember::game::EntryRefusal::UnsupportedMatch);
	// One human a side reads two picks and plays each whole team.
	CHECK(LaunchOf(BattleLaunchFromRoom(Match())).lineup == sfxt::game::Lineup::Singles);
	// Scramble plays the same four picks the same way: only the lineup differs.
	match.payloads[3] = picks::ToPayload(partner1);
	match.pairPlay = sf4e::room::PairPlay::Scramble;
	CHECK(LaunchOf(BattleLaunchFromRoom(match)).lineup == sfxt::game::Lineup::Scramble);
	CHECK_EQ(Text(LaunchOf(BattleLaunchFromRoom(match)).teams[1].partner.code), std::string("NIN"));
}

// The table's pair play makes the lineup of a match of four; a match of two is Singles whatever the rule says; any
// other count is no match the game plays, refused rather than played as singles. PairPlayOf is the way back.
void ThePairPlayIsTheLineup() {
	using sf4e::room::PairPlay;
	using sfxt::game::Lineup;
	for (const PairPlay play : {PairPlay::Scramble, PairPlay::Tag}) {
		const auto two = LineupOf(2, play);
		CHECK(std::holds_alternative<Lineup>(two) && std::get<Lineup>(two) == Lineup::Singles);
		for (const int odd : {0, 1, 3, 5, 6}) {
			const auto refused = LineupOf(odd, play);
			CHECK(std::holds_alternative<LaunchRefused>(refused));
			if (const auto* why = std::get_if<LaunchRefused>(&refused))
				CHECK(why->reason == ember::game::EntryRefusal::UnsupportedMatch);
		}
	}
	const auto scramble = LineupOf(4, PairPlay::Scramble), tag = LineupOf(4, PairPlay::Tag);
	CHECK(std::holds_alternative<Lineup>(scramble) && std::get<Lineup>(scramble) == Lineup::Scramble);
	CHECK(std::holds_alternative<Lineup>(tag) && std::get<Lineup>(tag) == Lineup::Tag);
	CHECK(PairPlayOf(Lineup::Tag) == PairPlay::Tag && PairPlayOf(Lineup::Scramble) == PairPlay::Scramble);
	CHECK(PairPlayOf(Lineup::DuoVsSolo) == PairPlay::DuoVsSolo && PairPlayOf(Lineup::CoopTraining) == PairPlay::CoopTraining);
	const auto duo = LineupOf(3, PairPlay::DuoVsSolo), coop = LineupOf(2, PairPlay::CoopTraining);
	CHECK(std::holds_alternative<Lineup>(duo) && std::get<Lineup>(duo) == Lineup::DuoVsSolo);
	CHECK(std::holds_alternative<Lineup>(coop) && std::get<Lineup>(coop) == Lineup::CoopTraining);
	for (const PairPlay play : {PairPlay::DuoVsSolo, PairPlay::CoopTraining})
		for (const int count : {0, 1, 2, 3, 4, 5, 6}) {
			const bool valid = (play == PairPlay::DuoVsSolo && count == 3) || (play == PairPlay::CoopTraining && count == 2);
			if (valid) CHECK(std::holds_alternative<Lineup>(LineupOf(count, play)));
			else CHECK(std::holds_alternative<LaunchRefused>(LineupOf(count, play)));
		}
	// A match of the wrong raw count for a new pair play launches nothing.
	RoomMatch wrong = Match();
	wrong.fighters = 2;
	wrong.pairPlay = PairPlay::DuoVsSolo;
	CHECK(Refusal(wrong) == ember::game::EntryRefusal::UnsupportedMatch);
	wrong = Match();
	wrong.fighters = 3;
	wrong.pairPlay = PairPlay::CoopTraining;
	CHECK(Refusal(wrong) == ember::game::EntryRefusal::UnsupportedMatch);
	// Unknown PairPlay values are refused at every fighter count, including 2 seats.
	for (const int raw : {4, 99, 255}) {
		const auto bad = static_cast<PairPlay>(raw);
		for (const int count : {2, 3, 4}) {
			const auto refused = LineupOf(count, bad);
			CHECK(std::holds_alternative<LaunchRefused>(refused));
			if (const auto* why = std::get_if<LaunchRefused>(&refused))
				CHECK(why->reason == ember::game::EntryRefusal::UnsupportedMatch);
		}
		RoomMatch badTwo = Match();
		badTwo.fighters = 2;
		badTwo.pairPlay = bad;
		CHECK(Refusal(badTwo) == ember::game::EntryRefusal::UnsupportedMatch);
	}
	CHECK(PairPlayOf(Lineup::Singles) == PairPlay::Scramble);
	CHECK(PairPlayOf(static_cast<Lineup>(99)) == PairPlay::Scramble);
	// A room's match of three fighters launches nothing.
	RoomMatch three = Match();
	three.fighters = 3;
	CHECK(Refusal(three) == ember::game::EntryRefusal::UnsupportedMatch);
}

// DuoVsSolo: three machines in the room's seat order (seat 0 left point, seat 1 right solo's whole team, seat 2 left
// partner). The left team is seats 0 and 2's points, the right the whole team seat 1 picked; three native player
// records {0, 1, 2}, not a fan-out.
void DuoVsSoloLaunchesTheLeftPairAndTheRightSolosWholeTeam() {
	RoomMatch match = Match();
	picks::SeatTeam partner0;
	partner0.team.point = {roster::FighterIdOf("CNL"), 0, static_cast<int>(Colour::Custom2)};
	partner0.team.partner = {roster::FighterIdOf("RYU"), 0, static_cast<int>(Colour::Own)};
	partner0.palettes = {kBlueJin, looks::Palette{}};
	partner0.voices = {sfxt::game::Voice::English, sfxt::game::Voice::Default};
	match.fighters = 3;
	match.pairPlay = sf4e::room::PairPlay::DuoVsSolo;
	match.picks[2] = picks::ToPick(partner0.team);
	match.payloads[2] = picks::ToPayload(partner0);
	const sfxt::game::BattleLaunch launch = LaunchOf(BattleLaunchFromRoom(match));
	CHECK(launch.lineup == sfxt::game::Lineup::DuoVsSolo);
	CHECK_EQ(Text(launch.teams[0].point.code), std::string("RYU")); // seat 0's point
	CHECK(launch.teams[0].point.palette == kRedHead);
	CHECK(launch.teams[0].point.voice == sfxt::game::Voice::Japanese);
	CHECK_EQ(Text(launch.teams[0].partner.code), std::string("CNL")); // seat 2's point, its own metadata
	CHECK(launch.teams[0].partner.palette == kBlueJin);
	CHECK(launch.teams[0].partner.voice == sfxt::game::Voice::English);
	CHECK_EQ(Text(launch.teams[1].point.code), std::string("KAZ")); // seat 1's whole team
	CHECK_EQ(Text(launch.teams[1].partner.code), std::string("JIN"));
	CHECK(launch.teams[1].partner.palette == kBlueJin);
	CHECK(launch.teams[1].partner.voice == sfxt::game::Voice::Default);
	const sfxt::game::LaunchShape shape = sfxt::game::ShapeOf(sfxt::game::Lineup::DuoVsSolo);
	const std::array<int, 4> devices{0, 1, 2, 2};
	CHECK(shape.devices == devices);
	CHECK_EQ(shape.players, 3);
	CHECK_EQ(shape.scramble, 0);
}

// CoopTraining: two machines; the left pair is seat 0's point and seat 1's point, each with that seat's own metadata,
// and the deterministic dummy right team is seat 0's valid whole pick for now.
void CoopTrainingBuildsTheLeftPairAndTheSeatsWholePickAsDummy() {
	RoomMatch match = Match();
	match.fighters = 2;
	match.pairPlay = sf4e::room::PairPlay::CoopTraining;
	const sfxt::game::BattleLaunch launch = LaunchOf(BattleLaunchFromRoom(match));
	CHECK(launch.lineup == sfxt::game::Lineup::CoopTraining);
	CHECK_EQ(Text(launch.teams[0].point.code), std::string("RYU"));
	CHECK(launch.teams[0].point.palette == kRedHead);
	CHECK_EQ(Text(launch.teams[0].partner.code), std::string("KAZ")); // seat 1's point, its own costume and colour
	CHECK_EQ(launch.teams[0].partner.costume, 2);
	CHECK_EQ(launch.teams[0].partner.colour, 1);
	CHECK(launch.teams[0].partner.palette == looks::Palette{});
	CHECK(launch.teams[0].partner.voice == sfxt::game::Voice::English);
	CHECK_EQ(Text(launch.teams[1].point.code), std::string("RYU")); // seat 0's whole pick
	CHECK_EQ(Text(launch.teams[1].partner.code), std::string("MGM"));
	CHECK(launch.teams[1].partner.palette == looks::Palette{});
	CHECK(launch.teams[1].partner.voice == sfxt::game::Voice::English);
	const sfxt::game::LaunchShape shape = sfxt::game::ShapeOf(sfxt::game::Lineup::CoopTraining);
	const std::array<int, 4> devices{0, 1, 2, 2};
	CHECK(shape.devices == devices);
	CHECK_EQ(shape.players, 3);
	CHECK_EQ(shape.scramble, 0);
}

// All floors (the game's own default): the battle starts on floor 0 and the floor-change gate is set; a fixed floor starts
// there with the gate clear. A one-floor stage is all floors.
void AllFloorsStartsOnTheFirstAndChanges() {
	RoomMatch match = Match();
	match.stage = roster::StageChoice(roster::StageIdOf("MSR"), roster::Floors::All());
	sfxt::game::BattleLaunch launch = LaunchOf(BattleLaunchFromRoom(match));
	CHECK(launch.floors == sfxt::game::Floors::All());
	CHECK_EQ(launch.floors.StartingFloor(), 0);
	CHECK(launch.floors.Change());
	match.stage = roster::StageChoice(roster::StageIdOf("MSR"), roster::Floors::Fixed(1));
	launch = LaunchOf(BattleLaunchFromRoom(match));
	CHECK_EQ(launch.floors.StartingFloor(), 1);
	CHECK(!launch.floors.Change());
	match.stage = roster::StageChoice(roster::StageIdOf("UWZ"), roster::Floors::All());
	launch = LaunchOf(BattleLaunchFromRoom(match));
	CHECK(launch.floors == sfxt::game::Floors::All());
}

} // namespace

int main() {
	EveryOfferedLookIsOneTheGameDraws();
	ALookTheRosterLacksIsRefused();
	TheRoomsMatchIsTheLaunch();
	AllFloorsStartsOnTheFirstAndChanges();
	TheSameRoomDataIsTheSameLaunchOnEveryMachine();
	WhatTheGameCannotPlayIsRefused();
	APayloadTheTeamCannotCarryIsRefused();
	AStandardPickLaunchesTheTournamentSet();
	APresetPickLaunchesTheCapcomPreset();
	ATableOfPairsLaunchesEachMembersPoint();
	DuoVsSoloLaunchesTheLeftPairAndTheRightSolosWholeTeam();
	CoopTrainingBuildsTheLeftPairAndTheSeatsWholePickAsDummy();
	ThePairPlayIsTheLineup();
	std::puts("room_launch_test: ok");
	return 0;
}
