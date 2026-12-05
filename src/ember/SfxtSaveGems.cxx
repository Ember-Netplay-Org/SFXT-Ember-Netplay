// The gem units a player's choices give their team (SfxtSaveGems.hxx).
#include "ember/SfxtSaveGems.hxx"

#include "ember/SfxtGemText.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtRoster.hxx"
#include "game/GemUnits.hxx"
#include "sfxt/Sfxt.hxx"

#include "sf4e/sf4e__RuntimeSession.hxx"

#include <windows.h>

#include <algorithm>
#include <array>
#include <string>

namespace sfxte::savegems {

namespace {

const char* CodeOf(int fighter)
{
	const roster::Fighter* entry = roster::FighterAt(fighter);
	return entry ? entry->code : nullptr;
}

std::string Utf8(const std::u16string& text)
{
	if (text.empty()) return {};
	const auto* wide = reinterpret_cast<const wchar_t*>(text.data());
	const int size = WideCharToMultiByte(CP_UTF8, 0, wide, static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
	std::string out(static_cast<std::size_t>(size > 0 ? size : 0), ' ');
	if (size > 0) WideCharToMultiByte(CP_UTF8, 0, wide, static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
	return out;
}

// The tournament sets' names, as the community calls them.
constexpr std::array<const char*, gems::kStandardSlots> kStandardNames = {"Attack", "Defense", "Cross Gauge", "Pandora",
	"Balance"};

// A unit the save holds, as one of Ember's sets: packed, and only one the game's rules allow.
std::optional<GemSet> SetFromSave(const sfxt::game::SavedGemUnit& saved)
{
	gems::Unit unit = gems::kEmptyUnit;
	std::copy(saved.gems.begin(), saved.gems.end(), unit.begin());
	unit = gems::Packed(unit);
	if (unit == gems::kEmptyUnit || gems::Check(unit) != gems::UnitProblem::None) return std::nullopt;
	return GemSet{Utf8(saved.name), unit};
}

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

gems::Rule TableRule()
{
	const auto& netplay = ember::RuntimeSession::netplay;
	if (!netplay) return gems::Rule::Casual;
	const auto& lobby = netplay->client._lobbyData;
	const bool seated = !lobby.id.host.empty() || !lobby.id.key.empty();
	return seated && gems::ValidRule(lobby.gameRule) ? static_cast<gems::Rule>(lobby.gameRule) : gems::Rule::Casual;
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

picks::SfxtTeam RoomTeam(const picks::SfxtTeam& team)
{
	return FittedToRule(team, TableRule());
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
		if (gems::Allows(rule, choice) && UnitIn(choice, fighter, own)) options.push_back({choice, NameIn(choice, own)});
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

Copied CopyFromGameSave()
{
	Copied copied;
	for (int fighter = 0; fighter < roster::FighterCount(); ++fighter) {
		const sfxt::game::GemUnitsRead read = sfxt::game::SavedGemUnitsOf(roster::FighterAt(fighter)->code);
		if (!read.units) {
			// A fighter the save has no record for (the console guests on a save from before them) is not a failure.
			if (read.error != sfxt::game::GemReadError::NoFighter)
				sfxt::Log("gems: %s's saved units could not be read: %s", roster::FighterAt(fighter)->code, sfxt::game::Describe(read.error));
			continue;
		}
		copied.saveRead = true;
		for (int set = 0; set < gems::kOwnSets; ++set) {
			const std::optional<GemSet> fromSave = SetFromSave((*read.units)[static_cast<std::size_t>(set)]);
			const GemSet& mine = GemSetsOf(fighter)[static_cast<std::size_t>(set)];
			if (!fromSave || mine.unit != gems::kEmptyUnit || !mine.name.empty()) continue;
			copied.sets += SetGemSet(fighter, set, *fromSave) ? 1 : 0;
		}
	}
	sfxt::Log("gems: %d sets copied from the game's save%s", copied.sets, copied.saveRead ? "" : " (it could not be read)");
	return copied;
}

} // namespace sfxte::savegems
