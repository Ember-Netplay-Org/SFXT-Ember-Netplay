// A room's match as the game's Versus launch (src/ember/RoomLaunch.hxx): both teams through the pick codec, the stage
// choice through the roster, the room's rules and seed; what the game cannot play is refused with the runtime's reason.

#include "ember/RoomLaunch.hxx"

#include "ember/SfxtPick.hxx"
#include "ember/SfxtRoster.hxx"

#include <cstdio>
#include <string>
#include <variant>

#include "test_support.hxx"

using namespace sfxte;

namespace {

RoomMatch Match() {
	picks::SfxtTeam p1;
	p1.point = {roster::FighterIdOf("RYU"), 1, 3};
	p1.partner = {roster::FighterIdOf("MGM"), 0, 0}; // a console guest
	picks::SfxtTeam p2;
	p2.point = {roster::FighterIdOf("KAZ"), 2, 4};
	p2.partner = {roster::FighterIdOf("JIN"), 0, 1};
	RoomMatch match;
	match.picks = {picks::ToPick(p1), picks::ToPick(p2)};
	match.stage = roster::StageChoice(roster::StageIdOf("MSR"), 2);
	match.rounds = 1;
	match.roundSeconds = 30;
	match.seed = 0xC0FFEE;
	return match;
}

std::string Text(const std::array<char, 4>& code) {
	return code.data();
}

void TheRoomsMatchIsTheLaunch() {
	const RoomLaunch result = BattleLaunchFromRoom(Match());
	CHECK(std::holds_alternative<sfxt::game::BattleLaunch>(result));
	const auto& launch = std::get<sfxt::game::BattleLaunch>(result);
	CHECK_EQ(Text(launch.teams[0].point.code), std::string("RYU"));
	CHECK_EQ(launch.teams[0].point.costume, 1); // still counted from 0: VersusLaunch adds the game's 1
	// A pick's colour 3 is the custom colour file (1, counted from 0) painted with palette id 4; colour 0 is the
	// costume's own colours (file 0, no paint).
	CHECK_EQ(launch.teams[0].point.colour, 1);
	CHECK_EQ(launch.teams[0].point.palette[0], 4);
	CHECK_EQ(launch.teams[0].partner.colour, 0);
	CHECK_EQ(launch.teams[0].partner.palette[0], 0);
	CHECK_EQ(Text(launch.teams[0].partner.code), std::string("MGM"));
	CHECK_EQ(Text(launch.teams[1].point.code), std::string("KAZ"));
	CHECK_EQ(launch.teams[1].point.costume, 2);
	CHECK_EQ(launch.teams[1].point.palette[0], 5);
	CHECK_EQ(Text(launch.teams[1].partner.code), std::string("JIN"));
	CHECK_EQ(Text(launch.stage), std::string("MSR"));
	CHECK_EQ(launch.floor, 2);
	CHECK_EQ(launch.rounds, 1);
	CHECK_EQ(launch.roundSeconds, 30);
	CHECK_EQ(launch.seed, 0xC0FFEEu);
}

ember::game::EntryRefusal Refusal(const RoomMatch& match) {
	const RoomLaunch result = BattleLaunchFromRoom(match);
	CHECK(std::holds_alternative<LaunchRefused>(result));
	return std::get<LaunchRefused>(result).reason;
}

void WhatTheGameCannotPlayIsRefused() {
	RoomMatch match = Match();
	match.picks[1].ultra = match.picks[1].fighter; // one fighter twice on a team
	CHECK(Refusal(match) == ember::game::EntryRefusal::UnsupportedMatch);
	match = Match();
	match.stage = roster::StageChoice(roster::StageIdOf("TRN"), 0); // Versus does not offer the Training stage
	CHECK(Refusal(match) == ember::game::EntryRefusal::UnsupportedStage);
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

// Every fighter, costume and colour the roster offers becomes a look the game draws: a colour file it has (the
// costume's own, or the custom one) and, for the custom one, a palette id of the two free colours and the DLC colours
// (2 to 59); the costume's own colours carry no paint. A white model is a custom colour with no paint or a file the
// game does not have (docs/design/EMBER_PICKS.md).
void EveryOfferedLookIsOneTheGameDraws() {
	constexpr int kFirstPaint = 2, kLastPaint = 59;
	int looks = 0;
	for (int id = 0; id < roster::FighterCount(); ++id)
		for (int costume = 0; costume < roster::FighterAt(id)->costumes; ++costume)
			for (int colour = 0; colour < roster::kColours; ++colour) {
				RoomMatch match = Match();
				picks::SfxtTeam team = picks::FromPick(match.picks[0]);
				team.point = {id, costume, colour};
				if (team.partner.id == id) team.partner.id = (id + 1) % roster::FighterCount();
				match.picks[0] = picks::ToPick(team);
				const RoomLaunch result = BattleLaunchFromRoom(match);
				if (!std::holds_alternative<sfxt::game::BattleLaunch>(result)) {
					CHECK(false);
					continue;
				}
				const sfxt::game::LaunchFighter& look = std::get<sfxt::game::BattleLaunch>(result).teams[0].point;
				CHECK_EQ(look.costume, costume);
				if (colour == 0) {
					CHECK_EQ(look.colour, 0);
					CHECK_EQ(look.palette[0], 0);
				} else {
					CHECK_EQ(look.colour, 1);
					CHECK(look.palette[0] >= kFirstPaint && look.palette[0] <= kLastPaint);
				}
				++looks;
			}
	// 55 fighters: 50 with 3 costumes, the 5 guests with 1 (const.lua), each with 59 colours.
	CHECK_EQ(looks, (50 * 3 + 5 * 1) * roster::kColours);
}

// A colour or costume the roster does not offer is not a launch: the room's pick is refused.
void ALookTheRosterLacksIsRefused() {
	for (const int colour : {-1, roster::kColours, 1000}) {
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

} // namespace

int main() {
	EveryOfferedLookIsOneTheGameDraws();
	ALookTheRosterLacksIsRefused();
	TheRoomsMatchIsTheLaunch();
	WhatTheGameCannotPlayIsRefused();
	std::puts("room_launch_test: ok");
	return 0;
}
