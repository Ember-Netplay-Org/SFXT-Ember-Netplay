// A room's match as the game's Versus launch (RoomLaunch.hxx).
#include "ember/RoomLaunch.hxx"

#include "ember/SfxtLook.hxx"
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

static_assert(looks::kClusters == sfxt::game::kPaletteClusters && looks::kMaxPaletteId == sfxt::game::kMaxPaletteId,
	"a look's palette is the request's customisation block");

// A fighter of a valid team: the costume stays counted from 0 (VersusLaunch adds the game's 1); the colour choice is the
// colour file and block the game's own select would send (SfxtLook.hxx).
LaunchFighter Fighter(const picks::SfxtFighter& fighter) {
	return {Code(roster::FighterAt(fighter.id)->code), fighter.costume, looks::ColourFileOf(fighter.colour), fighter.palette};
}

} // namespace

RoomLaunch BattleLaunchFromRoom(const RoomMatch& match) {
	BattleLaunch launch;
	for (std::size_t side = 0; side < 2; ++side) {
		if (!picks::ValidSeat(match.picks[side], match.payloads[side]))
			return LaunchRefused{EntryRefusal::UnsupportedMatch, "seat " + std::to_string(side + 1) + "'s team"};
		const picks::SfxtTeam team = picks::FromSeat(match.picks[side], match.payloads[side]);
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
