// SFxT's catalog (SfxtCatalog.hxx). Every rule is the pick codec's (SfxtPick.hxx) or the roster's (SfxtRoster.hxx):
// this file only hands them to Ember's shared code in its shape.
#include "ember/SfxtCatalog.hxx"

#include "ember/SfxtGems.hxx"
#include "ember/SfxtLook.hxx"
#include "ember/SfxtPick.hxx"
#include "ember/SfxtRoster.hxx"

#include "common/GameCatalog.hxx"
#include "common/SelectionPick.hxx"
#include "common/RandomPool.hxx"
#include "common/StageCatalog.hxx" // RandomStageId only

#include <array>
#include <iterator>
#include <optional>

namespace sfxte::catalog {

static_assert(kRandomStage == sf4e::selection::RandomStageId, "SFxT's Random stage is the library's");

namespace {

// The stages Random draws from: every stage but the Training stage.
const std::vector<int>& RandomStages()
{
	static const std::vector<int> stages = [] {
		std::vector<int> ids;
		for (int stage = 0; stage < roster::StageCount(); ++stage)
			if (roster::StageAt(stage)->kind != roster::StageKind::Training) ids.push_back(stage);
		return ids;
	}();
	return stages;
}

using sf4e::selection::Pick;

// The rounds and round times SFxT's Versus request takes (EMBER_VERSUS_RE.md: the online builder maps {1,3,5,7} rounds
// and 30, 60 or 99 seconds).
constexpr std::uint8_t kRoundCounts[] = {1, 3, 5, 7};
constexpr std::uint16_t kRoundTimes[] = {30, 60, 99};

bool ValidPick(const Pick& pick, bool)
{
	return picks::ValidPick(pick);
}

bool ValidStage(std::int64_t id)
{
	return roster::StageFloorOf(id).has_value();
}

// Every fighter is in the data every copy carries (const.lua's `unlock = 'default'`): nothing is locked or unowned.
bool FighterLocked(int, const sf4e::selection::Availability&)
{
	return false;
}

bool AvailablePick(const Pick& pick, bool, const sf4e::selection::Availability&, const sf4e::selection::InstalledContent*)
{
	return picks::ValidPick(pick);
}

bool NormalizePick(Pick& pick, bool, const sf4e::selection::Availability*, const sf4e::selection::InstalledContent*)
{
	return picks::FitPick(pick);
}

// Random is a stage drawn by `roll` from every stage but the Training stage, each as likely, on all its floors (the
// game's own default); a valid choice stays, any other is the first stage. Every copy has every stage, so nothing is
// left out (`unavailable` is always empty).
int ResolveStage(int choice, std::uint32_t roll, const sf4e::selection::RandomPool&, const sf4e::selection::InstalledContent*,
	const std::vector<std::int64_t>&)
{
	if (choice == kRandomStage) {
		const std::vector<int>& stages = RandomStages();
		const auto count = static_cast<std::uint32_t>(stages.size());
		return static_cast<int>(roster::StageChoice(stages[roll % count], roster::Floors::All()));
	}
	return static_cast<int>(ValidStage(choice) ? choice : VersusStageChoices().front());
}

const char* FighterName(int fighter)
{
	return roster::FighterAt(fighter)->name;
}

// Costumes in the pick count from 0, as the catalog wants (EMBER_PICKS.md).
int CostumeCount(int fighter)
{
	return roster::FighterAt(fighter)->costumes;
}

// const.lua's order: the select screen's own order is not read (EMBER_PICKS.md, not verified 5).
static_assert(roster::kMaxFighters == ember::MaxFighters, "the roster never has more fighters than the catalog's order holds");
const std::array<int, ember::MaxFighters>& RosterOrder()
{
	static const std::array<int, ember::MaxFighters> order = [] {
		std::array<int, ember::MaxFighters> ids{};
		for (int id = 0; id < roster::FighterCount(); ++id) ids[static_cast<std::size_t>(id)] = id;
		return ids;
	}();
	return order;
}

// The team as Ember's screens show it (TEAM_SEAT.md in the library): the point, then the partner, each in the costume and
// colour the pick carries. A partner the pick does not name (no fighter of the roster, or the point again: a room
// that has the point alone shares the Ultra as -1) is none.
ember::Lineup ShownTeam(const Pick& pick)
{
	const picks::SfxtTeam team = picks::FromPick(pick);
	const bool named = roster::FighterAt(team.partner.id) && team.partner.id != team.point.id;
	return {{{team.point.id, team.point.costume, team.point.colour}, {named ? team.partner.id : -1, team.partner.costume, team.partner.colour}}, 2};
}

// The table's gem rule (gems::Rule), its choices in the rule's numbers.
constexpr const char* kGemRuleChoices[] = {"Standard", "Casual", "Off"};
static_assert(std::size(kGemRuleChoices) == gems::kRules, "a name for every gem rule");
static_assert(static_cast<int>(gems::Rule::Standard) == 0 && static_cast<int>(gems::Rule::Casual) == 1 &&
	static_cast<int>(gems::Rule::Off) == 2, "the names follow the rule's numbers");
constexpr ember::GameRule kGemRule = {"Gems",
	"Standard: each fighter carries one of the five tournament sets (Attack, Defense, Cross Gauge, Pandora, Balance). "
	"Casual: any set, the ones players built themselves too. Off: no gems.",
	kGemRuleChoices, gems::kRules};

// A side of a table of pairs (two players a side, each one fighter: docs/design/EMBER_2V2.md 2.2) fields two different
// fighters, as the game's own select never offers one fighter twice on a team. Each player's fighter is their pick's point.
bool DifferentPoints(const Pick& lead, const Pick& partner)
{
	return lead.fighter != partner.fighter;
}

ember::GameCatalog MakeCatalog()
{
	return {roster::FighterCount(), roster::kMaxCostumes, looks::kColourChoices,
		// The partner rides in `ultra`: every fighter is an Ultra choice.
		roster::FighterCount(), &ValidPick, &ValidStage,
		{roster::FighterIdOf("RYU"), roster::FighterIdOf("KAZ"), roster::FighterIdOf("CNL"), roster::FighterIdOf("NIN")},
		static_cast<int>(kRandomStage), &FighterLocked, &AvailablePick, &NormalizePick, &ResolveStage, &FighterName, &CostumeCount, RosterOrder().data(),
		kRoundCounts, static_cast<int>(std::size(kRoundCounts)), kRoundTimes, static_cast<int>(std::size(kRoundTimes)),
		false, true, false, &ShownTeam, static_cast<int>(picks::kPayloadBytes), &picks::ValidSeat, &kGemRule,
		&DifferentPoints};
}

} // namespace

const std::vector<std::int64_t>& VersusStageChoices()
{
	static const std::vector<std::int64_t> choices = [] {
		std::vector<std::int64_t> all;
		const auto add = [&all](int stage) {
			for (const roster::Floors floors : roster::FloorChoices(stage)) all.push_back(roster::StageChoice(stage, floors));
		};
		for (const int stage : RandomStages()) add(stage);
		for (int stage = 0; stage < roster::StageCount(); ++stage)
			if (roster::StageAt(stage)->kind == roster::StageKind::Training) add(stage);
		return all;
	}();
	return choices;
}

std::string StageName(std::int64_t choice)
{
	const std::optional<roster::StageFloor> place = roster::StageFloorOf(choice);
	if (!place) return {};
	const roster::Stage* stage = roster::StageAt(place->stage);
	if (place->floors.AllFloors()) return stage->name;
	return std::string(stage->name) + ", floor " + std::to_string(place->floors.StartingFloor() + 1);
}

} // namespace sfxte::catalog

namespace ember {

const GameCatalog& Catalog()
{
	static const GameCatalog catalog = sfxte::catalog::MakeCatalog();
	return catalog;
}

} // namespace ember
