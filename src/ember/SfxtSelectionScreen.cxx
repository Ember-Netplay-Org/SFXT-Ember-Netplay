// SFxT's pick screen (SfxtSelectionScreen.hxx).
#include "ember/SfxtSelectionScreen.hxx"

#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtCostumes.hxx"
#include "ember/SfxtGemChoice.hxx"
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
#include "session/RoomQueries.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"
#include "ui/MenuRows.hxx"
#include "ui/SelectionLabels.hxx"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sfxte {

namespace {

namespace loc = sf4e::loc;
using pickpages::Slot;
using sf4e::ui::MenuAction;
using sf4e::ui::MenuEntry;

// How long a line about the editor stays on the status line.
constexpr double kNoticeSeconds = 5;

// What this player fills: one fighter, their pick's point, where they sit at a table of pairs (the room's Teams Pairs,
// docs/design/EMBER_2V2.md 2.2); else the team.
const pickpages::Fills& FillsNow(const PickSnapshot& snapshot)
{
	const auto& room = snapshot.Room();
	const sf4e::room::Member* local = sf4e::room::FindMember(room, room.localMember);
	const sf4e::room::Table* table = local ? sf4e::room::SeatTable(room, *local) : nullptr;
	return table && table->teams == sf4e::room::Teams::Pairs ? pickpages::kOneFighterFills : pickpages::kTeamFills;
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

// The editor's titles: "Ryu · My set 2 · Rushdown" over its rows, "Ryu · My set 2 · Gem 3" over the list.
std::string EditorTitle(const gemchoice::Session& session, const gemchoice::TeamSets& own, bool setsPage)
{
	const gempages::Editing& editing = session.editing;
	const std::string fighter = std::string(roster::FighterAt(editing.fighter)->name) + gemtext::kSeparator;
	if (setsPage) return fighter + savegems::NameIn(gems::OwnChoice(editing.set), own[pickpages::SlotIndex(session.slot)]);
	return fighter + OwnSetLabel(editing.set) + gemtext::kSeparator + "Gem " + std::to_string(editing.place + 1);
}

// The parent's shortcut hints without its Options (Y): on the gem pages Y is the page's own.
std::vector<sf4e::ui::LegendHint> WithoutOptions(std::vector<sf4e::ui::LegendHint> hints)
{
	std::erase_if(hints, [](const sf4e::ui::LegendHint& hint) { return hint.press == sf4e::ui::MenuInput::Options; });
	return hints;
}

// Each fighter's gem icons, point first.
sf4e::ui::SeatMarks MarksOf(const gems::TeamUnits& units)
{
	sf4e::ui::SeatMarks marks;
	for (const gems::Unit& unit : units) marks.push_back(gemdraw::UnitMarks(unit));
	return marks;
}

// The room's view of the gems: every other seat's icons as its member shared them with their pick (the room checked
// them against their table's rule); then, at a table that plays gems, the two ways to the Gems page, the bar's Gems
// button and the table options' Gems row (between the look and the stage, where players looked for it), each with the
// sets the room match takes ("Attack & Pandora"), and this player's own seat's icons.
void FillGems(const PlayerPick& pick, const pickpages::Fills& fills, sf4e::ui::ShellView& view)
{
	view.fighterOptions = false;
	view.fighterOptionsButton.clear();
	view.fighterOptionsName.clear();
	view.seatMarks.clear();
	for (const sf4e::room::Member& member : view.room.members)
		if (member.id != view.room.localMember)
			if (const std::optional<gems::TeamUnits> units = picks::UnitsIn(member.seatPayload)) view.seatMarks[member.id] = MarksOf(*units);
	if (savegems::TableRule() == gems::Rule::Off) return;
	view.fighterOptions = true;
	const picks::SfxtTeam team = savegems::RoomTeam(pick.team);
	const pickpages::GemRows rows = GemRowsOf(pick);
	std::string names;
	for (const pickpages::SlotRows& slot : fills.slots)
		names += (names.empty() ? "" : " & ") + pickpages::ShownSet(rows[pickpages::SlotIndex(slot.slot)], (team.*slot.member).gems).name;
	view.fighterOptionsButton = pickpages::words::kGems;
	view.fighterOptionsName = names;
	view.seatMarks[view.room.localMember] = MarksOf(savegems::UnitsOf(team));
}

// One frame of a picker page: all the menu shows of it. A page builds a whole one and ShowPage puts every part on the
// menu, so nothing one page set stays for the next frame's.
struct PageView {
	std::string title, status;
	std::vector<MenuEntry> entries;
	std::vector<sf4e::ui::LegendHint> hints;
	sf4e::ui::GameMenu::Detail detail;
	sf4e::ui::GameMenu::Body body;
	// The page's own pane beside the rows (`detail` draws it), this wide (unscaled); 0: the menu's own detail.
	float paneWidth = 0;
	std::vector<std::pair<std::string, std::string>> tabs;
	std::vector<sf4e::ui::SelectionImage> tabPictures;
	int tab = -1;
	std::vector<sf4e::ui::v2::HeaderChip> headerChips;
};

// The page on the menu with `status` on the status line; what the player did.
MenuAction ShowPage(sf4e::ui::GameMenu& menu, const PageView& view, const std::string& status)
{
	menu.shortcutHints = view.hints;
	menu.customDetail = view.paneWidth > 0;
	menu.paneWidth = view.paneWidth;
	menu.tabs = view.tabs;
	menu.tabPictures = view.tabPictures;
	menu.tab = view.tab;
	menu.headerChips = view.headerChips;
	return menu.Draw(view.title.c_str(), view.entries, status.c_str(), view.detail, 1, {}, view.body);
}

// What the pick pages (the board, the team page, the stage cards) read this frame.
struct PickFrame {
	const PlayerPick& pick;
	// The team the pages show: the stored one, or while a card of the board has the focus the team Select on it would
	// make. `gemRows` are its fighters' rows; a row is stepped only while the two are the same team.
	const PlayerPick& shown;
	pickpages::Rights rights;
	Slot marked;
	const art::Board& board;
	const pickpages::GemRows& gemRows;
	const std::vector<sf4e::ui::LegendHint>& hints;
};

// The team page: its value rows, and the team and the stage's card beside them, as wide as the board's pane.
PageView TeamPage(const PickFrame& frame, sf4e::ui::MenuNavigation&)
{
	PageView view;
	view.title = pickpages::FilledName(frame.pick, frame.rights.fills);
	view.status = loc::T(frame.rights.editable ? "selection.status_adjust" : "selection.locked_detail");
	view.entries = pickpages::TeamRows(frame.pick, frame.rights, frame.gemRows);
	view.hints = frame.hints;
	view.paneWidth = pickdraw::kPaneWidth;
	view.detail = [&frame](const std::string& focus) { pickdraw::DrawTeamPane(frame.pick, focus, frame.gemRows, frame.rights.fills.slots); };
	return view;
}

PageView StagePage(const PickFrame& frame, sf4e::ui::MenuNavigation& nav)
{
	PageView view;
	view.title = loc::T("selection.stage_title");
	view.entries = pickpages::StageCards(StageOrderNow(), frame.rights);
	view.status = DetailOf(view.entries, nav.Focus());
	view.hints = frame.hints;
	view.body = [&frame](const std::vector<MenuEntry>& cards, sf4e::ui::MenuNavigation& navigation, MenuAction& action, float height,
	                     const sf4e::ui::MenuVisualFeedback&) { pickdraw::DrawStageCards(cards, navigation, action, height, frame.pick); };
	return view;
}

// The board's cards and, beside them, the team pane's entries; a focus on none of them (a first visit) starts on the
// marked slot's fighter.
PageView BoardPage(const PickFrame& frame, sf4e::ui::MenuNavigation& nav)
{
	PageView view;
	view.title = loc::T("screen.selection");
	view.entries = pickpages::BoardEntries(frame.board, frame.pick, frame.marked, frame.rights);
	std::ranges::move(pickpages::PaneEntries(frame.shown, frame.rights, frame.gemRows), std::back_inserter(view.entries));
	if (!EntryOf(view.entries, nav.Focus())) nav.Prefer(pickpages::CardOf(frame.pick, frame.marked));
	view.status = DetailOf(view.entries, nav.Focus());
	view.hints = frame.hints;
	view.body = [&frame](const std::vector<MenuEntry>& cards, sf4e::ui::MenuNavigation& navigation, MenuAction& action, float height,
	                     const sf4e::ui::MenuVisualFeedback&) {
		pickdraw::DrawBoard(cards, navigation, action, height,
		                    {frame.board, frame.pick, frame.shown, frame.marked, frame.rights.editable, frame.rights.fills.slots});
	};
	return view;
}

using PickPage = PageView (*)(const PickFrame&, sf4e::ui::MenuNavigation&);
// The pick pages by screen id; the board answers every other id (its own, and the shell's first visit).
constexpr std::pair<std::string_view, PickPage> kPickPages[] = {{pickpages::kTeam, TeamPage}, {pickpages::kStagePage, StagePage}};

PickPage PickPageOf(std::string_view screen)
{
	for (const auto& [id, page] : kPickPages)
		if (id == screen) return page;
	return BoardPage;
}

// What the gem pages (the Gems page, the editor and its list) read this frame.
struct GemFrame {
	const gemchoice::Session& session;
	const PlayerPick& pick;
	const gemchoice::TeamSets& own;
	const std::vector<gemchoice::Card>& cards;
	const gemtext::Words& words;
	const GemSet& edited;
	bool editable;
	std::span<const pickpages::SlotRows> filled; // the slots the player fills: the page's tabs
	// The parent's shortcut hints without its Options (Y): on the gem pages Y is the page's own.
	std::vector<sf4e::ui::LegendHint> hints;
};

// The parent's hints with the page's own Y first, where it has one.
std::vector<sf4e::ui::LegendHint> WithOwnOptions(std::vector<sf4e::ui::LegendHint> hints, const char* label)
{
	if (label)
		if (std::optional<sf4e::ui::LegendHint> own = sf4e::ui::ShortcutHint(sf4e::ui::MenuInput::Options, label))
			hints.insert(hints.begin(), std::move(*own));
	return hints;
}

// The Gems page: the shown fighter's cards under a tab per fighter, with the focused card's edit hint first on Y. The
// pane says what the status line would, so the status line keeps to notices.
PageView GemCardsPage(const GemFrame& frame, sf4e::ui::MenuNavigation& nav)
{
	PageView view;
	view.title = pickpages::words::kGems;
	view.entries = gemchoice::Entries(frame.cards, frame.words, frame.editable);
	const gemchoice::Card* focused = gemchoice::CardWithId(frame.cards, nav.Focus());
	view.hints = WithOwnOptions(frame.hints, focused && frame.editable ? gemchoice::EditHint(*focused) : nullptr);
	view.tabs = gemchoice::FighterTabs(frame.pick, frame.filled);
	view.tab = gemchoice::TabOf(frame.session);
	view.body = [&frame](const std::vector<MenuEntry>& shown, sf4e::ui::MenuNavigation& navigation, MenuAction& action, float height,
	                     const sf4e::ui::MenuVisualFeedback&) { gemdraw::DrawChoiceCards(shown, navigation, action, height, frame.cards); };
	return view;
}

// The editor: the set's rows and the set's pane, the header saying how saving goes.
PageView GemSetsPage(const GemFrame& frame, sf4e::ui::MenuNavigation&)
{
	PageView view;
	view.title = EditorTitle(frame.session, frame.own, true);
	view.entries = gempages::SetRows(frame.edited, frame.words, frame.editable);
	view.hints = frame.hints;
	view.headerChips = {gemdraw::SaveChip(frame.session.saved)};
	view.body = [&frame](const std::vector<MenuEntry>& shown, sf4e::ui::MenuNavigation& navigation, MenuAction& action, float height,
	                     const sf4e::ui::MenuVisualFeedback&) {
		gemdraw::DrawSetPage(shown, navigation, action, height, frame.session.editing, frame.edited);
	};
	return view;
}

// The editor's list: the search, every gem it finds under its kind's tabs, and the focused row's pane.
PageView GemListPage(const GemFrame& frame, sf4e::ui::MenuNavigation& nav)
{
	PageView view;
	view.title = EditorTitle(frame.session, frame.own, false);
	view.entries = gempages::ListRows(frame.session.editing, frame.edited, ListedGems(), gempages::Query(frame.session.editing, nav), frame.editable);
	view.hints = WithOwnOptions(frame.hints, gempages::kSearchHint);
	view.headerChips = {gemdraw::SaveChip(frame.session.saved)};
	view.tabs = gempages::ListTabs(frame.words);
	view.tabPictures = gemdraw::TabPictures();
	view.tab = gempages::TabOf(frame.session.editing);
	view.body = [&frame](const std::vector<MenuEntry>& shown, sf4e::ui::MenuNavigation& navigation, MenuAction& action, float height,
	                     const sf4e::ui::MenuVisualFeedback&) {
		const gempages::Editing& editing = frame.session.editing;
		gemdraw::DrawListPage(shown, navigation, action, height,
			{ListedGems(), editing, frame.edited, std::string(gempages::Query(editing, navigation))});
	};
	return view;
}

using GemPage = PageView (*)(const GemFrame&, sf4e::ui::MenuNavigation&);
constexpr std::pair<std::string_view, GemPage> kGemPages[] = {
	{gemchoice::kPage, GemCardsPage}, {gempages::kSetsPage, GemSetsPage}, {gempages::kListPage, GemListPage}};

// The gem page `screen` names; null for a pick page.
GemPage GemPageOf(std::string_view screen)
{
	for (const auto& [id, page] : kGemPages)
		if (id == screen) return page;
	return nullptr;
}

} // namespace

std::string PickScreen::Summary() const
{
	const PlayerPick& pick = CurrentPick(whose_);
	return pickpages::FilledName(pick, pickpages::kTeamFills) + " / " + pickpages::LookName(pick.team.point);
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
void SfxtPicker::FillView(const PickSnapshot& snapshot, sf4e::ui::ShellView& view)
{
	overlay::Pictures().Prefetch();
	const PlayerPick& pick = CurrentPick(Whose::Player);
	const pickpages::Fills& fills = FillsNow(snapshot);
	view.selectedPick = picks::ToPick(savegems::RoomTeam(pick.team));
	view.selectedRandom = pick.random;
	view.fighterName = pickpages::FilledName(pick, fills);
	view.appearanceName = pickpages::LookName(pick.team.point);
	view.selectionSummary = view.fighterName + " / " + view.appearanceName;
	view.stageName = sf4e::ui::StageLabel(static_cast<int>(pick.stage), nullptr);
	view.colorSteps = true;
	// The table page's Ultra row is the partner (SfxtLocale.inc calls it Partner), where the player fills one. The
	// fighters' options are their gem sets (FillGems).
	const bool partner = fills.Of(Slot::Partner) != nullptr;
	view.ultraName = partner ? std::string(roster::FighterAt(pick.team.partner.id)->name) : std::string();
	view.ultraSteps = partner;
	FillGems(pick, fills, view);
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
	const pickpages::Rights rights = pickpages::RightsOf(whose_, snapshot.canEditSelection, roomStage, FillsNow(snapshot));
	const sf4e::ui::EmbeddedReturn& embedded = sf4e::ui::EmbeddedReturnContext();
	if (sf4e::ui::TakeEmbeddedFresh()) pickpages::Open(embedded.openOn, CurrentPick(whose_), nav, state_);
	menu_.rootName = loc::T("screen.selection");
	menu_.exitName = embedded.exitName;
	TakeEditedColours();
	const std::string screen = nav.Screen();
	if (GemPageOf(screen)) return DrawGems(screen, rights, embedded.shortcutHints);
	const PlayerPick pick = CurrentPick(whose_);
	const Looks& looks = RememberedLooks(whose_);
	const art::Board board = BoardNow(whose_);
	const PlayerPick shown = pickpages::PickedOn(pick, state_.marked, nav.Focus(), looks, rights).value_or(pick);
	const pickpages::GemRows gemRows = GemRowsOf(shown);
	const PickFrame frame{pick, shown, rights, state_.marked, board, gemRows, embedded.shortcutHints};
	const PageView view = PickPageOf(screen)(frame, nav);
	const MenuAction action = ShowPage(menu_, view, StatusNow(view.status));
	if (action.kind == MenuAction::Shortcut) sf4e::ui::ForwardMenuAction(action);
	const pickpages::Outcome outcome = pickpages::Answer(action, screen, nav, state_, pick, rights, looks, gemRows);
	if (outcome.store) SetPick(*outcome.store, whose_);
	if (outcome.customize) OpenEditor(pick.team.*pickpages::RowsOf(*outcome.customize).member);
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

void PickScreen::DrawGems(const std::string& screen, const pickpages::Rights& rights, const std::vector<sf4e::ui::LegendHint>& hints)
{
	const bool editable = rights.editable;
	auto& nav = menu_.navigation;
	const PlayerPick pick = CurrentPick(whose_);
	const gems::Rule rule = savegems::TableRule();
	const gemchoice::TeamSets own{GemSetsOf(pick.team.point.id), GemSetsOf(pick.team.partner.id)};
	if (screen == gemchoice::kPage) gemchoice::Follow(gems_, nav.Focus(), rights.fills.slots);
	const std::vector<gemchoice::Card> cards = gemchoice::Cards(pick, own, rule, gems_.slot);
	const GemFrame frame{gems_, pick, own, cards, gemtext::GameWords(), gemchoice::EditedSet(gems_, own), editable, rights.fills.slots,
		WithoutOptions(hints)};
	const PageView view = GemPageOf(screen)(frame, nav);
	const MenuAction action = ShowPage(menu_, view, StatusNow({}));
	// The parent's shortcuts go on to it, all but Y (the page's own) and a tab of the page.
	if (action.kind == MenuAction::Shortcut && action.id.empty() && action.delta != sf4e::ui::MenuInput::Options)
		sf4e::ui::ForwardMenuAction(action);
	const gemchoice::Outcome outcome = gemchoice::Answer(action, screen, nav, gems_, state_, {pick, own, rule, editable, cards});
	// Every change is stored as it is made, and the status line says where it went.
	if (outcome.set) {
		const bool stored = SetGemSet(gems_.editing.fighter, gems_.editing.set, *outcome.set);
		gems_.saved = stored ? gempages::SaveState::Saved : gempages::SaveState::Failed;
		Notice(stored ? gempages::SavedLine(gems_.editing.set, *outcome.set) : "This set could not be saved.");
	}
	if (outcome.search) {
		nav.Focus(gempages::kSearchRow, view.entries);
		nav.Choose(view.entries);
	}
	if (outcome.pick) SetPick(*outcome.pick, whose_);
	if (outcome.copyFromSave) Notice(gemchoice::CopiedLine(savegems::CopyFromGameSave()));
	if (!outcome.notice.empty()) Notice(outcome.notice);
	if (outcome.close) sf4e::ui::ForwardMenuAction({MenuAction::Close});
}

std::string PickScreen::StatusNow(std::string status) const
{
	return !notice_.empty() && ImGui::GetTime() < noticeUntil_ ? notice_ : status;
}

void PickScreen::Notice(std::string text)
{
	notice_ = std::move(text);
	noticeUntil_ = ImGui::GetTime() + kNoticeSeconds;
}

} // namespace sfxte
