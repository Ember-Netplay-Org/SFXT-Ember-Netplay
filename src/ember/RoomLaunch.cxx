// A room's match as the game's Versus launch (RoomLaunch.hxx).
#include "ember/RoomLaunch.hxx"

#include "ember/SfxtLook.hxx"
#include "ember/SfxtPick.hxx"
#include "ember/SfxtRoster.hxx"

#include <cstring>
#include <type_traits>

namespace sfxte {

namespace {

using sfxt::game::BattleLaunch;
using sfxt::game::LaunchFighter;
using ember::game::EntryRefusal;

std::array<char, 4> Code(const char* text) {
	std::array<char, 4> code{};
	std::strncpy(code.data(), text, 3);
	return code;
}

// A fighter of a valid team: the costume stays counted from 0 (VersusLaunch adds the game's 1); the colour choice is the
// colour file and block the game's own select would send (SfxtLook.hxx); the gem slots are the seat's unit for it; the
// voice is the one the seat carries for it.
LaunchFighter Fighter(const picks::SfxtFighter& fighter, const looks::Palette& palette, const gems::Unit& unit, sfxt::game::Voice voice) {
	return {Code(roster::FighterAt(fighter.id)->code), fighter.costume, looks::ColourFileOf(fighter.colour), palette, unit, voice};
}

static_assert(std::is_same_v<gems::Unit, sfxt::game::Gems>, "a unit is the battle's five gem slots");

} // namespace

sfxt::game::LaunchTeam LaunchTeamOf(const picks::SeatTeam& seat) {
	return {Fighter(seat.team.point, seat.palettes[0], seat.units[0], seat.voices[0]),
		Fighter(seat.team.partner, seat.palettes[1], seat.units[1], seat.voices[1])};
}

std::array<char, 4> StageCodeOf(const roster::StageFloor& stage) {
	return Code(roster::StageAt(stage.stage)->code);
}

RoomLaunch BattleLaunchFromRoom(const RoomMatch& match) {
	BattleLaunch launch;
	for (std::size_t side = 0; side < 2; ++side) {
		if (!picks::ValidSeat(match.picks[side], match.payloads[side], match.gameRule))
			return LaunchRefused{EntryRefusal::UnsupportedMatch, "seat " + std::to_string(side + 1) + "'s team"};
		launch.teams[side] = LaunchTeamOf(picks::FromSeat(match.picks[side], match.payloads[side]));
	}
	const std::optional<roster::StageFloor> stage = roster::VersusStageOf(match.stage);
	if (!stage) return LaunchRefused{EntryRefusal::UnsupportedStage, "stage choice " + std::to_string(match.stage)};
	launch.stage = StageCodeOf(*stage);
	launch.floors = stage->floors;
	launch.rounds = match.rounds;
	launch.roundSeconds = match.roundSeconds;
	launch.seed = match.seed;
	if (const std::optional<sfxt::game::LaunchRefusal> refusal = sfxt::game::CheckLaunch(launch))
		return LaunchRefused{EntryRefusal::UnsupportedMatch, sfxt::game::Describe(*refusal)};
	return launch;
}

TrainingLaunchOrWhy TrainingLaunchFrom(const picks::SeatTeam& player, const picks::SeatTeam& dummy, std::int64_t stage, int device)
{
	if (!picks::ValidTeam(player.team)) return std::string("the player's team is not one the game has");
	if (!picks::ValidTeam(dummy.team)) return std::string("the dummy's team is not one the game has");
	const std::optional<roster::StageFloor> place = roster::VersusStageOf(stage);
	if (!place) return "stage choice " + std::to_string(stage) + " is not a Versus stage";
	sfxt::game::TrainingLaunch launch;
	launch.teams = {LaunchTeamOf(player), LaunchTeamOf(dummy)};
	launch.stage = StageCodeOf(*place);
	launch.floors = place->floors;
	launch.device = device;
	if (const std::optional<sfxt::game::TrainingRefusal> refusal = sfxt::game::CheckTrainingLaunch(launch))
		return std::string(sfxt::game::Describe(*refusal));
	return launch;
}

} // namespace sfxte
