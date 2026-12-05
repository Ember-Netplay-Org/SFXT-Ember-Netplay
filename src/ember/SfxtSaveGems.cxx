// The gem units a player's choices give their team (SfxtSaveGems.hxx): what a choice gives and is called, read from the
// tables and the pick store. The parts that read the room's session and the game's save are SfxtSaveGemsLive.cxx, so the
// picker's tests link this alone.
#include "ember/SfxtSaveGems.hxx"

#include "ember/SfxtGemText.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtRoster.hxx"

#include <array>
#include <string>

namespace sfxte::savegems {

namespace {

const char* CodeOf(int fighter)
{
	const roster::Fighter* entry = roster::FighterAt(fighter);
	return entry ? entry->code : nullptr;
}

// The tournament sets' names, as the community calls them.
constexpr std::array<const char*, gems::kStandardSlots> kStandardNames = {"Attack", "Defense", "Cross Gauge", "Pandora",
	"Balance"};

} // namespace

std::optional<gems::Unit> UnitFor(gems::Choice choice, int fighter)
{
	return UnitIn(choice, fighter, GemSetsOf(fighter));
}

std::optional<gems::Unit> UnitIn(gems::Choice choice, int fighter, const FighterGemSets& own)
{
	if (choice == gems::Choice::None) return std::nullopt;
	if (const std::optional<int> set = gems::OwnOf(choice)) {
		const gems::Unit& unit = own[static_cast<std::size_t>(*set)].unit;
		return unit == gems::kEmptyUnit ? std::nullopt : std::optional<gems::Unit>(unit);
	}
	const char* code = CodeOf(fighter);
	return code ? gems::FixedUnit(choice, code) : std::nullopt;
}

picks::SfxtTeam FittedToRule(const picks::SfxtTeam& team, gems::Rule rule)
{
	picks::SfxtTeam fitted = team;
	for (picks::SfxtFighter* fighter : {&fitted.point, &fitted.partner})
		fighter->gems = FittedIn(fighter->gems, fighter->id, GemSetsOf(fighter->id), rule);
	return fitted;
}

gems::Choice FittedIn(gems::Choice choice, int fighter, const FighterGemSets& own, gems::Rule rule)
{
	return gems::Allows(rule, choice) && UnitIn(choice, fighter, own) ? choice : gems::Choice::None;
}

gems::TeamUnits UnitsOf(const picks::SfxtTeam& team)
{
	gems::TeamUnits units = gems::kNoUnits;
	if (const std::optional<gems::Unit> unit = UnitFor(team.point.gems, team.point.id)) units[0] = *unit;
	if (const std::optional<gems::Unit> unit = UnitFor(team.partner.gems, team.partner.id)) units[1] = *unit;
	return units;
}

std::vector<Option> OptionsFor(int fighter, gems::Rule rule)
{
	const FighterGemSets& own = GemSetsOf(fighter);
	std::vector<Option> options{{gems::Choice::None, NameIn(gems::Choice::None, own)}};
	for (int n = 1; n < gems::kChoices; ++n) {
		const auto choice = static_cast<gems::Choice>(n);
		if (FittedIn(choice, fighter, own, rule) == choice) options.push_back({choice, NameIn(choice, own)});
	}
	return options;
}

std::string NameIn(gems::Choice choice, const FighterGemSets& own)
{
	if (const std::optional<int> set = gems::StandardOf(choice)) return kStandardNames[static_cast<std::size_t>(*set)];
	if (const std::optional<int> preset = gems::PresetOf(choice)) return "Capcom set " + std::to_string(*preset + 1);
	if (const std::optional<int> set = gems::OwnOf(choice)) {
		const std::string& name = own[static_cast<std::size_t>(*set)].name;
		return name.empty() ? OwnSetLabel(*set) : OwnSetLabel(*set) + gemtext::kSeparator + name;
	}
	return "No gems";
}

const char* RuleLine(gems::Rule rule)
{
	switch (rule) {
	case gems::Rule::Standard: return "This table plays the tournament sets.";
	case gems::Rule::Casual: return "Any set, your own too.";
	case gems::Rule::Off: return "This table plays without gems.";
	}
	return "";
}

} // namespace sfxte::savegems
