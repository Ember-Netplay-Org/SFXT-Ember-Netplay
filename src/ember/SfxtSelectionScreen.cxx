// SFxT's pick screen (SfxtSelectionScreen.hxx).
#include "ember/SfxtSelectionScreen.hxx"

#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtRoster.hxx"

#include "common/Localization.hxx"
#include "ui/MenuRows.hxx"
#include "ui/RowId.hxx"

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace sfxte {

namespace {

namespace loc = sf4e::loc;
using sf4e::ui::MenuAction;
using sf4e::ui::MenuChoice;
using sf4e::ui::MenuEntry;
using sf4e::ui::SelectionStart;

// One member of the team, by the rows that show it.
struct Member {
	const char* heading;
	const char* fighterRow;
	const char* costumeRow;
	const char* colourRow;
	picks::SfxtFighter picks::SfxtTeam::*fighter;
	picks::SfxtFighter picks::SfxtTeam::*other;
};
constexpr Member kMembers[] = {
	{"Point", "point", "point-costume", "point-colour", &picks::SfxtTeam::point, &picks::SfxtTeam::partner},
	{"Partner", "partner", "partner-costume", "partner-colour", &picks::SfxtTeam::partner, &picks::SfxtTeam::point},
};
constexpr const char* kGems = "gems";
constexpr const char* kStage = "stage";
constexpr const char* kDone = "done";

std::string OptionId(std::int64_t value)
{
	return std::to_string(value);
}

std::optional<int> OptionOf(const std::string& id)
{
	return sf4e::ui::RowKey<int>(id, "");
}

// The fighters a member may take: every one but the other member's.
std::vector<int> FightersFor(const picks::SfxtTeam& team, const Member& member)
{
	std::vector<int> ids;
	for (int id = 0; id < roster::FighterCount(); ++id)
		if (id != (team.*member.other).id) ids.push_back(id);
	return ids;
}

std::vector<int> Numbers(int count)
{
	std::vector<int> numbers;
	for (int n = 0; n < count; ++n) numbers.push_back(n);
	return numbers;
}

std::vector<int> StageSteps()
{
	return std::vector<int>(catalog::VersusStageChoices().begin(), catalog::VersusStageChoices().end());
}

// A value row: Left and Right step it, Select lists `choices`.
MenuEntry StepRow(const char* id, std::string label, std::string value, const char* detail, bool enabled,
	std::vector<MenuChoice> choices, std::int64_t chosen, const char* group)
{
	MenuEntry row = sf4e::ui::Value(id, std::move(label), std::move(value), loc::T(detail), enabled);
	row.choices = std::move(choices);
	row.chosen = OptionId(chosen);
	row.group = group;
	return row;
}

std::vector<MenuChoice> NumberChoices(int count, bool editable)
{
	std::vector<MenuChoice> choices;
	for (int n = 0; n < count; ++n) choices.push_back({OptionId(n), std::to_string(n + 1), std::string(), editable});
	return choices;
}

void AddMemberRows(std::vector<MenuEntry>& rows, const picks::SfxtTeam& team, const Member& member, bool editable)
{
	const picks::SfxtFighter& fighter = team.*member.fighter;
	const roster::Fighter& entry = *roster::FighterAt(fighter.id);
	const int taken = (team.*member.other).id;
	std::vector<MenuChoice> fighters;
	for (int id = 0; id < roster::FighterCount(); ++id) {
		// The other member's fighter stays in the list, where the player looks for it, and says why it cannot be chosen.
		fighters.push_back({OptionId(id), roster::FighterAt(id)->name, id == taken ? "Already on your team" : std::string(),
			editable && id != taken});
	}
	const char* adjusts = editable ? "selection.adjust_saves" : "selection.locked_detail";
	rows.push_back(StepRow(member.fighterRow, loc::T("selection.fighter"), entry.name, adjusts, editable, std::move(fighters),
		fighter.id, member.heading));
	rows.push_back(StepRow(member.costumeRow, loc::T("selection.costume"), std::to_string(fighter.costume + 1), adjusts,
		editable && entry.costumes > 1, NumberChoices(entry.costumes, editable), fighter.costume, member.heading));
	rows.push_back(StepRow(member.colourRow, loc::T("selection.color_row"), std::to_string(fighter.colour + 1), adjusts, editable,
		NumberChoices(roster::kColours, editable), fighter.colour, member.heading));
}

std::vector<MenuEntry> TeamRows(const PlayerPick& pick, bool editable, bool stageEditable)
{
	std::vector<MenuEntry> rows;
	for (const Member& member : kMembers) AddMemberRows(rows, pick.team, member, editable);
	// SFxT's gems are not read yet (EMBER_PICKS.md, not verified 2): every team plays without them, and the row says so.
	MenuEntry gems = sf4e::ui::Value(kGems, "Gems", loc::T("common.off"), "Gems are off in Ember's matches for now.", false);
	gems.group = "Match";
	rows.push_back(std::move(gems));
	std::vector<MenuChoice> stages;
	for (const std::int64_t choice : catalog::VersusStageChoices())
		stages.push_back({OptionId(choice), catalog::StageName(choice), std::string(), editable && stageEditable});
	rows.push_back(StepRow(kStage, loc::T("selection.stage"), catalog::StageName(pick.stage),
		!editable ? "selection.locked_detail" : stageEditable ? "selection.adjust_saves" : "selection.only_p1_stage",
		editable && stageEditable, std::move(stages), pick.stage, "Match"));
	rows.push_back(sf4e::ui::Row(kDone, loc::T("keyboard.done"), loc::T("selection.status_editable")));
	return rows;
}

// The team or stage a step or a choice on row `id` makes, from `pick`; nothing for another row or a choice it cannot take.
std::optional<PlayerPick> Applied(const MenuAction& action, PlayerPick pick)
{
	const bool step = action.kind == MenuAction::Adjust;
	const std::optional<int> chosen = OptionOf(action.text);
	const auto take = [&](auto& value, const std::vector<int>& allowed) {
		if (step) sf4e::ui::Step(value, allowed, action.delta);
		else if (chosen && std::find(allowed.begin(), allowed.end(), *chosen) != allowed.end()) value = *chosen;
		else return false;
		return true;
	};
	for (const Member& member : kMembers) {
		picks::SfxtFighter& fighter = pick.team.*member.fighter;
		const int costumes = roster::FighterAt(fighter.id)->costumes;
		if (action.id == member.fighterRow && take(fighter.id, FightersFor(pick.team, member))) return pick;
		if (action.id == member.costumeRow && take(fighter.costume, Numbers(costumes))) return pick;
		if (action.id == member.colourRow && take(fighter.colour, Numbers(roster::kColours))) return pick;
	}
	if (action.id == kStage && take(pick.stage, StageSteps())) return pick;
	return std::nullopt;
}

// The row a page the shell opens for one change starts on.
const char* RowFor(SelectionStart start)
{
	switch (start) {
	case SelectionStart::Costumes: return kMembers[0].costumeRow;
	case SelectionStart::LookUltra:
	case SelectionStart::Ultras: return kMembers[1].fighterRow;
	case SelectionStart::Stage: return kStage;
	case SelectionStart::Board:
	case SelectionStart::Roster:
	case SelectionStart::Options: break;
	}
	return kMembers[0].fighterRow;
}

// "Costume 2, color 14", as Home sums a look up.
std::string Look(const picks::SfxtFighter& fighter)
{
	return loc::Tf("home.selection_appearance", std::string(loc::T("selection.costume")) + " " + std::to_string(fighter.costume + 1),
		std::to_string(fighter.colour + 1));
}

} // namespace

void SfxtPicker::FillView(const Snapshot&, sf4e::ui::ShellView& view) const
{
	const PlayerPick& pick = CurrentPick();
	const char* point = roster::FighterAt(pick.team.point.id)->name;
	const char* partner = roster::FighterAt(pick.team.partner.id)->name;
	view.selectedPick = picks::ToPick(pick.team);
	view.fighterName = std::string(point) + " & " + partner;
	view.appearanceName = Look(pick.team.point);
	view.selectionSummary = view.fighterName + " / " + view.appearanceName;
	view.stageName = catalog::StageName(pick.stage);
	view.colorSteps = true;
	// The table page's Ultra row is the partner (SfxtLocale.inc calls it Partner); SFxT's fighters have no options.
	view.ultraName = partner;
	view.ultraSteps = true;
	view.fighterOptions = false;
}

bool SfxtPicker::Step(const sf4e::ui::SelectionStep& step, const Snapshot& snapshot) const
{
	const bool partner = step.field == sf4e::ui::SelectionStep::Field::Ultra;
	if (!(partner ? snapshot.canChangeUltra : snapshot.canEditSelection)) return false;
	PlayerPick pick = CurrentPick();
	if (partner) {
		sf4e::ui::Step(pick.team.partner.id, FightersFor(pick.team, kMembers[1]), step.delta);
		pick.team.partner.costume = pick.team.partner.colour = 0;
	} else {
		sf4e::ui::Step(pick.team.point.colour, Numbers(roster::kColours), step.delta);
	}
	SetPick(pick);
	return true;
}

void SfxtPicker::AddPick(sf4e::commands::Ready& ready) const
{
	const PlayerPick& pick = CurrentPick();
	ready.pick = picks::ToPick(pick.team);
	ready.stage = static_cast<int>(pick.stage);
}

void SfxtPicker::Draw(bool, const Snapshot& snapshot)
{
	const bool editable = snapshot.canEditSelection;
	// The stage is this player's out of a room, or as P1 in one.
	const bool stageEditable = snapshot.session.room == sf4e::netplay::RoomState::Idle || snapshot.localSlot == 0;
	const sf4e::ui::EmbeddedReturn& embedded = sf4e::ui::EmbeddedReturnContext();
	if (sf4e::ui::TakeEmbeddedFresh()) {
		menu_.navigation.Home();
		menu_.navigation.Prefer(RowFor(embedded.openOn));
	}
	menu_.rootName = loc::T("screen.selection");
	menu_.exitName = embedded.exitName;
	menu_.shortcutHints = embedded.shortcutHints;
	const PlayerPick& pick = CurrentPick();
	const std::vector<MenuEntry> rows = TeamRows(pick, editable, stageEditable);
	const char* status = editable ? "selection.status_adjust" : "selection.locked_detail";
	const MenuAction action = menu_.Draw(loc::T("screen.selection"), rows, loc::T(status));
	if (action.kind == MenuAction::Close || action.kind == MenuAction::Shortcut) sf4e::ui::ForwardMenuAction(action);
	if (action.kind == MenuAction::Activate && action.id == kDone) sf4e::ui::ForwardMenuAction({MenuAction::Close});
	if (!editable || (action.kind != MenuAction::Adjust && action.kind != MenuAction::Chosen)) return;
	if (const std::optional<PlayerPick> changed = Applied(action, pick)) SetPick(*changed);
}

} // namespace sfxte
