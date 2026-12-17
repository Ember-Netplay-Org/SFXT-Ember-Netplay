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

namespace {

struct RoomLineupRule {
	int fighters;
	sf4e::room::PairPlay pairPlay;
	sfxt::game::Lineup lineup;
};
// Explicit valid (fighters, PairPlay) pairs. Singles accepts both Scramble (default) and Tag (kept for compatibility
// with tables whose pair rule remained Tag); any unknown PairPlay or mismatched count is refused.
constexpr RoomLineupRule kRoomLineups[] = {
	{sfxt::game::SeatsOf(sfxt::game::Lineup::Singles), sf4e::room::PairPlay::Scramble, sfxt::game::Lineup::Singles},
	{sfxt::game::SeatsOf(sfxt::game::Lineup::Singles), sf4e::room::PairPlay::Tag, sfxt::game::Lineup::Singles},
	{sfxt::game::SeatsOf(sfxt::game::Lineup::Scramble), sf4e::room::PairPlay::Scramble, sfxt::game::Lineup::Scramble},
	{sfxt::game::SeatsOf(sfxt::game::Lineup::Tag), sf4e::room::PairPlay::Tag, sfxt::game::Lineup::Tag},
	{sfxt::game::SeatsOf(sfxt::game::Lineup::DuoVsSolo), sf4e::room::PairPlay::DuoVsSolo, sfxt::game::Lineup::DuoVsSolo},
	{sfxt::game::SeatsOf(sfxt::game::Lineup::CoopTraining), sf4e::room::PairPlay::CoopTraining, sfxt::game::Lineup::CoopTraining},
};

} // namespace

std::variant<sfxt::game::Lineup, LaunchRefused> LineupOf(int fighters, sf4e::room::PairPlay pairPlay) {
	for (const RoomLineupRule& rule : kRoomLineups)
		if (rule.fighters == fighters && rule.pairPlay == pairPlay) return rule.lineup;
	return LaunchRefused{EntryRefusal::UnsupportedMatch,
		"a match of " + std::to_string(fighters) + " fighters with pair play " + std::to_string(static_cast<int>(pairPlay))};
}

sf4e::room::PairPlay PairPlayOf(sfxt::game::Lineup lineup) {
	for (const RoomLineupRule& rule : kRoomLineups)
		if (rule.lineup == lineup) return rule.pairPlay;
	return sf4e::room::PairPlay::Scramble;
}

RoomLaunch BattleLaunchFromRoom(const RoomMatch& match) {
	BattleLaunch launch;
	const auto lineup = LineupOf(match.fighters, match.pairPlay);
	if (const auto* refused = std::get_if<LaunchRefused>(&lineup)) return *refused;
	launch.lineup = std::get<sfxt::game::Lineup>(lineup);
	const sfxt::game::LineupSpec& spec = *sfxt::game::SpecOf(launch.lineup);
	std::array<picks::SeatTeam, sfxt::game::kMaxSlots> seats{};
	for (int slot = 0; slot < spec.seats; ++slot) {
		const auto at = static_cast<std::size_t>(slot);
		if (!picks::ValidSeat(match.picks[at], match.payloads[at], match.gameRule))
			return LaunchRefused{EntryRefusal::UnsupportedMatch, "seat " + std::to_string(slot + 1) + "'s pick"};
		seats[at] = picks::FromSeat(match.picks[at], match.payloads[at]);
	}
	for (std::size_t side = 0; side < 2; ++side) {
		const sfxt::game::SidePick& pick = spec.sidePicks[side];
		launch.teams[side] = pick.IsPair() ? PairTeamOf(seats[pick.point], seats[pick.partner]) : LaunchTeamOf(seats[pick.point]);
	}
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
