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

// A fighter of a valid team: the costume stays counted from 0 (VersusLaunch adds the game's 1); the colour choice is the
// colour file and block the game's own select would send (SfxtLook.hxx).
LaunchFighter Fighter(const picks::SfxtFighter& fighter, const looks::Palette& palette) {
	return {Code(roster::FighterAt(fighter.id)->code), fighter.costume, looks::ColourFileOf(fighter.colour), palette};
}

} // namespace

sfxt::game::LaunchTeam LaunchTeamOf(const picks::SeatTeam& seat) {
	return {Fighter(seat.team.point, seat.palettes[0]), Fighter(seat.team.partner, seat.palettes[1])};
}

namespace {

// A side of two humans: the lead's point, then the partner's point, each with its own colours.
sfxt::game::LaunchTeam PairTeamOf(const picks::SeatTeam& lead, const picks::SeatTeam& partner) {
	return {Fighter(lead.team.point, lead.palettes[0]), Fighter(partner.team.point, partner.palettes[0])};
}

} // namespace

std::array<char, 4> StageCodeOf(const roster::StageFloor& stage) {
	return Code(roster::StageAt(stage.stage)->code);
}

RoomLaunch BattleLaunchFromRoom(const RoomMatch& match) {
	BattleLaunch launch;
	launch.sidePlayers = match.sidePlayers;
	std::array<picks::SeatTeam, sfxt::game::SlotsOf(sfxt::game::SidePlayers::Two)> seats{};
	for (int slot = 0; slot < match.Fighters(); ++slot) {
		const auto at = static_cast<std::size_t>(slot);
		if (!picks::ValidSeat(match.picks[at], match.payloads[at]))
			return LaunchRefused{EntryRefusal::UnsupportedMatch, "seat " + std::to_string(slot + 1) + "'s pick"};
		seats[at] = picks::FromSeat(match.picks[at], match.payloads[at]);
	}
	for (std::size_t side = 0; side < 2; ++side)
		launch.teams[side] = match.sidePlayers == sfxt::game::SidePlayers::Two ? PairTeamOf(seats[side], seats[side + 2]) : LaunchTeamOf(seats[side]);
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
