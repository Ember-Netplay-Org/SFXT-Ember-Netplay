// SFxT's pick screen (SfxtSelectionScreen.hxx).
#include "ember/SfxtSelectionScreen.hxx"

#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtCostumes.hxx"
#include "ember/SfxtGemDraw.hxx"
#include "ember/SfxtPickDraw.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtOverlay.hxx"
#include "ember/SfxtPictures.hxx"
#include "ember/SfxtLook.hxx"
#include "ember/SfxtRoster.hxx"
#include "ember/SfxtSaveGems.hxx"

#include "common/Localization.hxx"
#include "common/MatchWireTypes.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"
#include "ui/MenuRows.hxx"
#include "ui/SelectionLabels.hxx"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace sfxte {

namespace {

namespace loc = sf4e::loc;
using pickpages::Slot;
using sf4e::ui::MenuAction;
using sf4e::ui::MenuEntry;

// How long a line about the editor stays on the status line.
constexpr double kNoticeSeconds = 5;

// "Ryu & Ken", or "Random · Ryu & Ken" for a Random point.
std::string TeamName(const PlayerPick& pick)
{
	return pickpages::NameOf(pick, Slot::Point) + " & " + pickpages::NameOf(pick, Slot::Partner);
}

// The board `whose` pick is chosen on: the game's, once read; until then the roster eight across.
art::Board BoardNow(Whose whose)
{
	const GameArt* art = overlay::Pictures().Art();
	art::Board board = art ? art->fighters : art::PlaceOnBoard({}, roster::FighterCount(), [](std::string_view) { return -1; }, {});
	return pickpages::BoardFor(whose, std::move(board));
}

std::vector<int> StageOrderNow()
{
	const GameArt* art = overlay::Pictures().Art();
	return pickpages::StageOrder(art ? art->stages : art::Board{});
}

const MenuEntry* EntryOf(const std::vector<MenuEntry>& entries, const std::string& id)
{
	const auto found = std::find_if(entries.begin(), entries.end(), [&](const MenuEntry& e) { return e.id == id; });
	return found == entries.end() ? nullptr : &*found;
}

// The words of the entry `id`, the status line's while it has the focus.
std::string DetailOf(const std::vector<MenuEntry>& entries, const std::string& id)
{
	const MenuEntry* entry = EntryOf(entries, id);
	return entry ? entry->detail : std::string();
}

// The runtime rolls a Random point for each game (room::RandomFighterPick): it hears whether the point is Random, and the
// team each fighter would make as the point, in the look last worn, the partner kept (the codec moves a partner the roll
// lands on to the next fighter, as choosing that point would). Checked every frame, told only when it changed.
struct RandomNote {
	bool random = false;
	sf4e::wire::ConfirmedCharaConditions lobby{};
	std::array<sf4e::wire::ConfirmedCharaConditions, ember::MaxFighters> remembered{};
	bool operator==(const RandomNote& other) const
	{
		return random == other.random && !std::memcmp(&lobby, &other.lobby, sizeof lobby) &&
			!std::memcmp(remembered.data(), other.remembered.data(), sizeof remembered);
	}
};

void NoteRandom(const PlayerPick& pick, const Looks& looks)
{
	RandomNote note;
	note.random = pick.random;
	const gems::Rule rule = savegems::TableRule();
	sf4e::selection::ToNative(picks::ToPick(savegems::FittedToRule(pick.team, rule)), note.lobby);
	for (int fighter = 0; fighter < roster::FighterCount(); ++fighter) {
		picks::SfxtTeam team = pick.team;
		team.point = LookIn(looks, fighter);
		sf4e::selection::ToNative(picks::ToPick(savegems::FittedToRule(picks::Fitted(team), rule)), note.remembered[static_cast<std::size_t>(fighter)]);
	}
	static std::optional<RandomNote> told;
	if (told && *told == note) return;
	told = note;
	sf4e::NetplayFacade::NoteRandomFighter(note.random, note.lobby, note.remembered);
}

// Each slot's Gems row this frame: the sets its fighter may carry under the table's rule. The dummy's team (Training) is
// out of any room, so Casual.
pickpages::GemRows GemRowsOf(const PlayerPick& pick)
{
	const gems::Rule rule = savegems::TableRule();
	pickpages::GemRows rows;
	for (const pickpages::SlotRows& slot : pickpages::kSlots)
		rows[pickpages::SlotIndex(slot.slot)] = {savegems::OptionsFor((pick.team.*slot.member).id, rule),
			savegems::RuleLine(rule)};
	return rows;
}

// Every gem as the list shows it, in the game's words: built at the list's first visit (the words never change).
const std::vector<gempages::ListedGem>& ListedGems()
{
	static const std::vector<gempages::ListedGem> listed = gempages::Listed(gemtext::GameWords());
	return listed;
}

// The gem pages' title: "Ryu · gem sets", "Ryu · My set 2 · Gem 3".
std::string GemTitle(const gempages::Editing& editing, bool setsPage)
{
	const roster::Fighter* fighter = roster::FighterAt(editing.fighter);
	const std::string name = std::string(fighter ? fighter->name : "") + gemtext::kSeparator;
	if (setsPage) return name + "gem sets";
	return name + OwnSetLabel(editing.set) + gemtext::kSeparator + "Gem " + std::to_string(editing.place + 1);
}

// Each fighter's gem icons, point first.
sf4e::ui::SeatMarks MarksOf(const gems::TeamUnits& units)
{
	sf4e::ui::SeatMarks marks;
	for (const gems::Unit& unit : units) marks.push_back(gemdraw::UnitMarks(unit));
	return marks;
}

// The room's view of the gems: every other seat's icons as its member shared them with their pick (the room checked
// them against their table's rule); then, at a table that plays gems, the bar's Gems button with the sets the room
// match takes ("Attack & Pandora") and this player's own seat's icons.
void FillGems(const PlayerPick& pick, sf4e::ui::ShellView& view)
{
	view.fighterOptionsButton.clear();
	view.fighterOptionsName.clear();
	view.seatMarks.clear();
	for (const sf4e::room::Member& member : view.room.members)
		if (member.id != view.room.localMember)
			if (const std::optional<gems::TeamUnits> units = picks::UnitsIn(member.seatPayload)) view.seatMarks[member.id] = MarksOf(*units);
	if (savegems::TableRule() == gems::Rule::Off) return;
	const picks::SfxtTeam team = savegems::RoomTeam(pick.team);
	const pickpages::GemRows rows = GemRowsOf(pick);
	std::string names;
	for (const pickpages::SlotRows& slot : pickpages::kSlots) {
		const std::size_t at = pickpages::SlotIndex(slot.slot);
		names += (at ? " & " : "") + pickpages::ShownSet(rows[at], (team.*slot.member).gems).name;
	}
	view.fighterOptionsButton = pickpages::words::kGems;
	view.fighterOptionsName = names;
	view.seatMarks[view.room.localMember] = MarksOf(savegems::UnitsOf(team));
}

} // namespace

std::string PickScreen::Summary() const
{
	const PlayerPick& pick = CurrentPick(whose_);
	return TeamName(pick) + " / " + pickpages::LookName(pick.team.point);
}

void SfxtPicker::FollowRandom(const PickSnapshot& snapshot)
{
	const PlayerPick& stored = CurrentPick(Whose::Player);
	if (stored.random && snapshot.randomRoll != rollTaken_ && roster::FighterAt(snapshot.randomFighter)) {
		rollTaken_ = snapshot.randomRoll;
		PlayerPick rolled = pickpages::WithFighter(stored, Slot::Point, snapshot.randomFighter, RememberedLooks(Whose::Player));
		rolled.random = true;
		SetPick(rolled, Whose::Player);
	}
	NoteRandom(CurrentPick(Whose::Player), RememberedLooks(Whose::Player));
}

// The shell fills its view each frame it is shown: the picker warms its pictures then (decoded off the frame, made
// textures a few milliseconds a frame), so it opens with every one of them ready.
void SfxtPicker::FillView(const PickSnapshot&, sf4e::ui::ShellView& view)
{
	overlay::Pictures().Prefetch();
	const PlayerPick& pick = CurrentPick(Whose::Player);
	const char* partner = roster::FighterAt(pick.team.partner.id)->name;
	view.selectedPick = picks::ToPick(savegems::RoomTeam(pick.team));
	view.selectedRandom = pick.random;
	view.fighterName = TeamName(pick);
	view.appearanceName = pickpages::LookName(pick.team.point);
	view.selectionSummary = view.fighterName + " / " + view.appearanceName;
	view.stageName = sf4e::ui::StageLabel(static_cast<int>(pick.stage), nullptr);
	view.colorSteps = true;
	// The table page's Ultra row is the partner (SfxtLocale.inc calls it Partner). The fighters' options are their gem
	// sets: a button of the room's bar (FillGems), not a row of the table options.
	view.ultraName = partner;
	view.ultraSteps = true;
	view.fighterOptions = false;
	FillGems(pick, view);
}

bool SfxtPicker::Step(const sf4e::ui::SelectionStep& step, const PickSnapshot& snapshot) const
{
	const bool partner = step.field == sf4e::ui::SelectionStep::Field::Ultra;
	if (!(partner ? snapshot.canChangeUltra : snapshot.canEditSelection)) return false;
	const PlayerPick& pick = CurrentPick(Whose::Player);
	SetPick(partner ? pickpages::WithPartnerStep(pick, step.delta, RememberedLooks(Whose::Player))
	                : pickpages::WithColourStep(pick, Slot::Point, step.delta), Whose::Player);
	return true;
}

void SfxtPicker::AddPick(sf4e::commands::Ready& ready) const
{
	const PlayerPick& pick = CurrentPick(Whose::Player);
	ready.pick = picks::ToPick(savegems::RoomTeam(pick.team));
	ready.stage = static_cast<int>(pick.stage);
}

void PickScreen::Draw(const PickSnapshot& snapshot)
{
	auto& nav = menu_.navigation;
	// The room lets this player choose the stage out of a room, or as P1 in one.
	const bool roomStage = snapshot.session.room == sf4e::netplay::RoomState::Idle || snapshot.localSlot == 0;
	const pickpages::Rights rights = pickpages::RightsOf(whose_, snapshot.canEditSelection, roomStage);
	const sf4e::ui::EmbeddedReturn& embedded = sf4e::ui::EmbeddedReturnContext();
	if (sf4e::ui::TakeEmbeddedFresh()) pickpages::Open(embedded.openOn, CurrentPick(whose_), nav, state_);
	menu_.rootName = loc::T("screen.selection");
	menu_.exitName = embedded.exitName;
	menu_.shortcutHints = embedded.shortcutHints;
	menu_.customDetail = false;
	menu_.paneWidth = 0;
	TakeEditedColours();
	const PlayerPick pick = CurrentPick(whose_);
	const Looks& looks = RememberedLooks(whose_);
	const std::string screen = nav.Screen();
	std::string title = menu_.rootName, status;
	std::vector<MenuEntry> entries;
	sf4e::ui::GameMenu::Detail detail;
	sf4e::ui::GameMenu::Body body;
	const art::Board board = BoardNow(whose_);
	const pickpages::GemRows gemRows = GemRowsOf(pick);
	const pickdraw::BoardView boardView{board, pick, state_.marked, looks, rights.editable, gemRows};
	const GemSet gemSet = GemSetsOf(gems_.fighter)[static_cast<std::size_t>(gems_.set)];
	const bool setsPage = screen == gempages::kSetsPage, gemPage = setsPage || screen == gempages::kListPage;
	if (gemPage) {
		entries = setsPage ? gempages::SetRows(gems_, gemSet, gemtext::GameWords(), rights.editable)
						   : gempages::ListRows(gems_, gemSet, ListedGems(), rights.editable);
		title = GemTitle(gems_, setsPage);
		status = DetailOf(entries, nav.Focus());
		menu_.customDetail = true;
		menu_.paneWidth = pickdraw::kPaneWidth;
		if (setsPage) detail = [this, &gemSet](const std::string&) { gemdraw::DrawSetPane(gems_, gemSet); };
		else detail = [this, &gemSet](const std::string& focus) { gemdraw::DrawListPane(gems_, gemSet, focus); };
	} else if (screen == pickpages::kTeam) {
		entries = pickpages::TeamRows(pick, rights, gemRows);
		title = TeamName(pick);
		status = loc::T(rights.editable ? "selection.status_adjust" : "selection.locked_detail");
		// The team and the stage's card beside the rows, as wide as the board's pane.
		menu_.customDetail = true;
		menu_.paneWidth = pickdraw::kPaneWidth;
		detail = [&pick, &gemRows](const std::string& focus) { pickdraw::DrawTeamPane(pick, focus, gemRows); };
	} else if (screen == pickpages::kStagePage) {
		entries = pickpages::StageCards(StageOrderNow(), rights);
		title = loc::T("selection.stage_title");
		status = DetailOf(entries, nav.Focus());
		body = [&pick](const std::vector<MenuEntry>& cards, sf4e::ui::MenuNavigation& navigation, MenuAction& action, float height,
				   const sf4e::ui::MenuVisualFeedback&) { pickdraw::DrawStageCards(cards, navigation, action, height, pick); };
	} else {
		entries = pickpages::BoardEntries(board, pick, state_.marked, rights);
		// A focus on no entry of the board (a first visit) starts on the marked slot's fighter.
		if (!EntryOf(entries, nav.Focus())) nav.Prefer(pickpages::CardOf(pick, state_.marked));
		status = DetailOf(entries, nav.Focus());
		body = [&boardView](const std::vector<MenuEntry>& cards, sf4e::ui::MenuNavigation& navigation, MenuAction& action, float height,
				   const sf4e::ui::MenuVisualFeedback&) { pickdraw::DrawBoard(cards, navigation, action, height, boardView); };
	}
	if (!notice_.empty() && ImGui::GetTime() < noticeUntil_) status = notice_;
	const MenuAction action = menu_.Draw(title.c_str(), entries, status.c_str(), detail, 1, {}, body);
	if (action.kind == MenuAction::Shortcut) sf4e::ui::ForwardMenuAction(action);
	if (gemPage) return AnswerGems(action, screen, gemSet, rights.editable);
	const pickpages::Outcome outcome = pickpages::Answer(action, screen, nav, state_, pick, rights, looks, gemRows);
	if (outcome.store) SetPick(*outcome.store, whose_);
	if (outcome.customize) OpenEditor(pick.team.*pickpages::RowsOf(*outcome.customize).member);
	if (outcome.gemSets) {
		const picks::SfxtFighter& member = pick.team.*pickpages::RowsOf(*outcome.gemSets).member;
		gempages::Open(nav, gems_, member.id, member.gems);
	}
	if (outcome.close) sf4e::ui::ForwardMenuAction({MenuAction::Close});
}

void PickScreen::OpenEditor(const picks::SfxtFighter& member)
{
	const std::optional<costumes::EditRefusal> refusal = costumes::Edit(member.id, member.costume, pickpages::EditSlotOf(member));
	if (refusal) Notice(costumes::Describe(*refusal));
}

// A visit to the editor that saved: the fighter wears what the editor showed last (its costume, in that custom colour).
void PickScreen::TakeEditedColours()
{
	const std::optional<costumes::EditResult> result = costumes::TakeEditResult();
	if (!result || !result->saved) return;
	const int fighter = roster::FighterIdOf(result->asked.fighter.c_str());
	SetPick(pickpages::WithEditedColours(CurrentPick(whose_), fighter, result->editedCostume, result->editedSlot), whose_);
	Notice("Colours saved: " + pickpages::CostumeName(result->editedCostume) + ", Custom " + std::to_string(result->editedSlot + 1));
}

void PickScreen::AnswerGems(const MenuAction& action, const std::string& screen, const GemSet& set, bool editable)
{
	if (action.kind == MenuAction::Close) return sf4e::ui::ForwardMenuAction({MenuAction::Close});
	const gempages::Outcome outcome = gempages::Answer(action, screen, menu_.navigation, gems_, set, editable);
	if (outcome.store && !SetGemSet(gems_.fighter, gems_.set, *outcome.store)) Notice("This set could not be saved.");
	if (outcome.copyFromSave) Notice(gempages::CopiedLine(savegems::CopyFromGameSave()));
	if (!outcome.notice.empty()) Notice(outcome.notice);
}

void PickScreen::Notice(std::string text)
{
	notice_ = std::move(text);
	noticeUntil_ = ImGui::GetTime() + kNoticeSeconds;
}

} // namespace sfxte
