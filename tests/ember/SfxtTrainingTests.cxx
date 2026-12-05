// Training's Ember side (src/ember/SfxtTraining, SfxtPickStore's dummy): the launch the picks make (both teams with their
// custom colours, the stage and floor, the device; what the game cannot play is refused with a reason), and the dummy's
// team in the pick file (its own team and looks, the player's until chosen, never Random).
#include <doctest/doctest.h>

#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtLook.hxx"
#include "ember/SfxtPick.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtRoster.hxx"
#include "ember/RoomLaunch.hxx"

#include <cstring>
#include <string>
#include <variant>

using namespace sfxte;

namespace {

constexpr looks::Palette kRedHead{4, 4, 2, 3, 0, 1, 63, 0, 0, 0};

picks::SeatTeam Seat(const char* point, const char* partner, int costume, looks::Colour colour, const looks::Palette& palette = {})
{
	picks::SeatTeam seat;
	seat.team.point = {roster::FighterIdOf(point), costume, static_cast<int>(colour)};
	seat.team.partner = {roster::FighterIdOf(partner), 0, static_cast<int>(looks::Colour::Own)};
	seat.palettes = {palette, looks::Palette{}};
	return seat;
}

} // namespace

TEST_CASE("the picks make the Training launch: both teams, the stage and floor, the device")
{
	const picks::SeatTeam player = Seat("RYU", "MGM", 1, looks::Colour::Custom1, kRedHead);
	const picks::SeatTeam dummy = Seat("KAZ", "JIN", 2, looks::Colour::Second);
	const TrainingLaunchOrWhy built = TrainingLaunchFrom(player, dummy, roster::StageChoice(roster::StageIdOf("MSR"), sfxt::game::Floors::Fixed(2)), 3);
	const auto* launch = std::get_if<sfxt::game::TrainingLaunch>(&built);
	REQUIRE(launch);
	CHECK(std::strcmp(launch->teams[0].point.code.data(), "RYU") == 0);
	CHECK(std::strcmp(launch->teams[0].partner.code.data(), "MGM") == 0);
	CHECK(std::strcmp(launch->teams[1].point.code.data(), "KAZ") == 0);
	CHECK(std::strcmp(launch->teams[1].partner.code.data(), "JIN") == 0);
	// Costumes counted from 0 (the game's writer adds 1); the colour is the file and block the game's select sends.
	CHECK(launch->teams[0].point.costume == 1);
	CHECK(launch->teams[0].point.colour == looks::ColourFileOf(static_cast<int>(looks::Colour::Custom1)));
	CHECK(launch->teams[0].point.palette == kRedHead);
	CHECK(launch->teams[1].point.costume == 2);
	CHECK(std::strcmp(launch->stage.data(), "MSR") == 0);
	CHECK(launch->floors == sfxt::game::Floors::Fixed(2));
	CHECK(launch->device == 3);
	CHECK(!sfxt::game::CheckTrainingLaunch(*launch));
}

TEST_CASE("a stage or team the game cannot play is refused with a reason")
{
	const picks::SeatTeam player = Seat("RYU", "KEN", 0, looks::Colour::Own);
	CHECK(std::holds_alternative<std::string>(TrainingLaunchFrom(player, player, catalog::kRandomStage, 0)));
	CHECK(std::holds_alternative<std::string>(TrainingLaunchFrom(player, player, -1, 0)));
	picks::SeatTeam twice = player;
	twice.team.partner = twice.team.point; // a team never has one fighter twice
	CHECK(std::holds_alternative<std::string>(TrainingLaunchFrom(twice, player, catalog::VersusStageChoices().front(), 0)));
	CHECK(std::holds_alternative<std::string>(TrainingLaunchFrom(player, twice, catalog::VersusStageChoices().front(), 0)));
	CHECK(std::holds_alternative<sfxt::game::TrainingLaunch>(TrainingLaunchFrom(player, player, catalog::VersusStageChoices().front(), 0)));
}

TEST_CASE("the dummy's team and looks round trip in the stored picks, apart from the player's")
{
	StoredPicks stored;
	stored.pick.team = {{roster::FighterIdOf("RYU"), 0, 0, gems::Choice::Preset1}, {roster::FighterIdOf("KEN"), 0, 0}};
	stored.pick.random = true;
	stored.pick.stage = catalog::VersusStageChoices().back();
	stored.looks[roster::FighterIdOf("RYU")] = {roster::FighterIdOf("RYU"), 2, 3};
	stored.dummy = picks::SfxtTeam{{roster::FighterIdOf("KAZ"), 1, 4}, {roster::FighterIdOf("JIN"), 0, 2, gems::SavedChoice(3)}};
	stored.dummyLooks[roster::FighterIdOf("KAZ")] = {roster::FighterIdOf("KAZ"), 1, 4};
	const StoredPicks back = PickFromJson(PickJson(stored));
	CHECK(back.pick == stored.pick);
	CHECK(back.looks == stored.looks);
	REQUIRE(back.dummy);
	CHECK(*back.dummy == *stored.dummy);
	CHECK(back.dummyLooks == stored.dummyLooks);
	// A file from before the dummy has none: the player's team stands in for it.
	CHECK(!PickFromJson(nlohmann::json::parse(R"({"point":{"fighter":"RYU"},"partner":{"fighter":"KEN"}})")).dummy);
	// A dummy the roster cannot make is fitted, as the player's pick is.
	const StoredPicks odd = PickFromJson(nlohmann::json::parse(R"({"dummy":{"point":{"fighter":"RYU"},"partner":{"fighter":"RYU"}}})"));
	REQUIRE(odd.dummy);
	CHECK(picks::ValidTeam(*odd.dummy));
}
