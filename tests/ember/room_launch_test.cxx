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
	p2.point = {roster::FighterIdOf("KAZ"), 2, 58};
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
	CHECK_EQ(launch.teams[0].point.colour, 3);
	CHECK_EQ(Text(launch.teams[0].partner.code), std::string("MGM"));
	CHECK_EQ(Text(launch.teams[1].point.code), std::string("KAZ"));
	CHECK_EQ(launch.teams[1].point.costume, 2);
	CHECK_EQ(launch.teams[1].point.colour, 58);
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

} // namespace

int main() {
	TheRoomsMatchIsTheLaunch();
	WhatTheGameCannotPlayIsRefused();
	std::puts("room_launch_test: ok");
	return 0;
}
