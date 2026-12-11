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

namespace {

// A side of two humans (docs/design/EMBER_2V2.md section 2.2): the lead's point, then the partner's point, each with its
// own colours, gems and voice.
sfxt::game::LaunchTeam PairTeamOf(const picks::SeatTeam& lead, const picks::SeatTeam& partner) {
	return {Fighter(lead.team.point, lead.palettes[0], lead.units[0], lead.voices[0]),
		Fighter(partner.team.point, partner.palettes[0], partner.units[0], partner.voices[0])};
}

} // namespace

std::array<char, 4> StageCodeOf(const roster::StageFloor& stage) {
	return Code(roster::StageAt(stage.stage)->code);
}

std::variant<sfxt::game::Lineup, LaunchRefused> LineupOf(int fighters, sf4e::room::PairPlay pairPlay) {
	if (fighters == sfxt::game::SlotsOf(sfxt::game::SidePlayers::One)) return sfxt::game::Lineup::Singles;
	if (fighters != sfxt::game::SlotsOf(sfxt::game::SidePlayers::Two))
		return LaunchRefused{EntryRefusal::UnsupportedMatch, "a match of " + std::to_string(fighters) + " fighters"};
	switch (pairPlay) {
	case sf4e::room::PairPlay::Scramble: return sfxt::game::Lineup::Scramble;
	case sf4e::room::PairPlay::Tag: return sfxt::game::Lineup::Tag;
	}
	return LaunchRefused{EntryRefusal::UnsupportedMatch, "pair play " + std::to_string(static_cast<int>(pairPlay))};
}

sf4e::room::PairPlay PairPlayOf(sfxt::game::Lineup lineup) {
	return lineup == sfxt::game::Lineup::Tag ? sf4e::room::PairPlay::Tag : sf4e::room::PairPlay::Scramble;
}

RoomLaunch BattleLaunchFromRoom(const RoomMatch& match) {
	BattleLaunch launch;
	const auto lineup = LineupOf(match.fighters, match.pairPlay);
	if (const auto* refused = std::get_if<LaunchRefused>(&lineup)) return *refused;
	launch.lineup = std::get<sfxt::game::Lineup>(lineup);
	std::array<picks::SeatTeam, sfxt::game::SlotsOf(sfxt::game::SidePlayers::Two)> seats{};
	for (int slot = 0; slot < match.fighters; ++slot) {
		const auto at = static_cast<std::size_t>(slot);
		if (!picks::ValidSeat(match.picks[at], match.payloads[at], match.gameRule))
			return LaunchRefused{EntryRefusal::UnsupportedMatch, "seat " + std::to_string(slot + 1) + "'s pick"};
		seats[at] = picks::FromSeat(match.picks[at], match.payloads[at]);
	}
	for (std::size_t side = 0; side < 2; ++side)
		launch.teams[side] = sfxt::game::SidePlayersOf(launch.lineup) == sfxt::game::SidePlayers::Two ? PairTeamOf(seats[side], seats[side + 2]) : LaunchTeamOf(seats[side]);
	const std::optional<roster::StageFloor> stage = roster::StageFloorOf(match.stage);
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

TrainingLaunchOrWhy TrainingLaunchFrom(const picks::SeatTeam& player, const picks::SeatTeam& dummy, std::int64_t stage)
{
	if (!picks::ValidTeam(player.team)) return std::string("the player's team is not one the game has");
	if (!picks::ValidTeam(dummy.team)) return std::string("the dummy's team is not one the game has");
	const std::optional<roster::StageFloor> place = roster::StageFloorOf(stage);
	if (!place) return "stage choice " + std::to_string(stage) + " is not one the game has";
	sfxt::game::TrainingLaunch launch;
	launch.teams = {LaunchTeamOf(player), LaunchTeamOf(dummy)};
	launch.stage = StageCodeOf(*place);
	launch.floors = place->floors;
	if (const std::optional<sfxt::game::TrainingRefusal> refusal = sfxt::game::CheckTrainingLaunch(launch))
		return std::string(sfxt::game::Describe(*refusal));
	return launch;
}

} // namespace sfxte
