// A room's match as the game's Versus launch (RoomLaunch.hxx).
#include "ember/RoomLaunch.hxx"

#include "ember/SfxtPick.hxx"
#include "ember/SfxtRoster.hxx"

#include <cstring>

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

// A fighter of a valid team: the costume stays counted from 0 (VersusLaunch adds the game's 1); the pick's colour is a
// colour file and the palette colour painted on it (a pick's colour index is not the game's number).
LaunchFighter Fighter(const picks::SfxtFighter& fighter) {
	LaunchFighter launch{Code(roster::FighterAt(fighter.id)->code), fighter.costume, roster::ColourFileOf(fighter.colour), {}};
	launch.palette.fill(static_cast<std::uint8_t>(roster::PaintOf(fighter.colour)));
	return launch;
}

} // namespace

RoomLaunch BattleLaunchFromRoom(const RoomMatch& match) {
	BattleLaunch launch;
	for (std::size_t side = 0; side < 2; ++side) {
		if (!picks::ValidPick(match.picks[side])) return LaunchRefused{EntryRefusal::UnsupportedMatch, "seat " + std::to_string(side + 1) + "'s team"};
		const picks::SfxtTeam team = picks::FromPick(match.picks[side]);
		launch.teams[side] = {Fighter(team.point), Fighter(team.partner)};
	}
	const std::optional<roster::StageFloor> stage = roster::VersusStageOf(match.stage);
	if (!stage) return LaunchRefused{EntryRefusal::UnsupportedStage, "stage choice " + std::to_string(match.stage)};
	launch.stage = Code(roster::StageAt(stage->stage)->code);
	launch.floor = stage->floor;
	launch.rounds = match.rounds;
	launch.roundSeconds = match.roundSeconds;
	launch.seed = match.seed;
	if (const std::optional<sfxt::game::LaunchRefusal> refusal = sfxt::game::CheckLaunch(launch))
		return LaunchRefused{EntryRefusal::UnsupportedMatch, sfxt::game::Describe(*refusal)};
	return launch;
}

} // namespace sfxte
