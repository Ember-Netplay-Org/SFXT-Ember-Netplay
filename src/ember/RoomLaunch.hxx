#pragma once

// A room's match as the game's Versus launch (docs/design/EMBER_MATCH_FLOW.md): the one place a room's match data
// becomes a game::BattleLaunch, for whichever battle plays it (a room's NetplayBattle, the developer's local battle).
// Both teams decode through the pick codec (SfxtPick) from each seat's pick and payload (the custom colours' palette
// ids), the stage choice through the roster (its stage and floors: roster::VersusStageOf), and the rules and seed are the room's. Every copy in the
// room builds the same launch from the same data: nothing here reads this machine's save. Pure: the adapter
// (RoomBattle) reads the room's match from the session client. Training's launch is built here too, from the same team
// and stage conversions (TrainingLaunchFrom), out of the player's own picks.

#include "ember/SfxtPick.hxx"
#include "ember/SfxtRoster.hxx"

#include "common/SeatPayload.hxx"
#include "common/SelectionPick.hxx"
#include "game/TrainingMode.hxx"
#include "game/VersusLaunch.hxx"
#include "sf4e/sf4e__GameAdapter.hxx"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>

namespace sfxte {

// The room's match as the session client holds it: the two seats' picks and payloads (P1 first), the stage choice, the
// rules and the seed.
struct RoomMatch {
	std::array<sf4e::selection::Pick, 2> picks{};
	std::array<sf4e::selection::SeatPayload, 2> payloads{};
	std::int64_t stage = -1;
	int rounds = 3;
	int roundSeconds = 99;
	std::uint32_t seed = 0;
	// The table's gem rule (room::Rules::gameRule, gems::Rule).
	std::uint8_t gameRule = 0;
};

// A match the game cannot play, with the runtime's reason and the log's.
struct LaunchRefused {
	ember::game::EntryRefusal reason;
	std::string why;
};
using RoomLaunch = std::variant<sfxt::game::BattleLaunch, LaunchRefused>;

RoomLaunch BattleLaunchFromRoom(const RoomMatch& match);

// A valid seat's team as the game's launch names it (costumes from 0, the colour file and block of SfxtLook, the
// palettes, the gem units and the voices), and a Versus stage's code: what every launch (a room's match, Training) is
// built from.
sfxt::game::LaunchTeam LaunchTeamOf(const picks::SeatTeam& seat);
std::array<char, 4> StageCodeOf(const roster::StageFloor& stage);

// The game's Training launch (docs/design/EMBER_TRAINING.md) from this player's own picks: each team with its custom
// colours' palettes, a stage choice that is not Random, the menu's device. A reason instead when the game cannot play
// it. Pure.
using TrainingLaunchOrWhy = std::variant<sfxt::game::TrainingLaunch, std::string>;
TrainingLaunchOrWhy TrainingLaunchFrom(const picks::SeatTeam& player, const picks::SeatTeam& dummy, std::int64_t stage, int device);

} // namespace sfxte
