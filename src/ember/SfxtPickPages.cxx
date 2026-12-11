// What SFxT's picker shows and does (SfxtPickPages.hxx).
#include "ember/SfxtPickPages.hxx"

#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtGemChoice.hxx"
#include "ember/SfxtLook.hxx"
#include "ember/SfxtRoster.hxx"

#include "common/Localization.hxx"
#include "ui/MenuRows.hxx"
#include "ui/RowId.hxx"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace sfxte::pickpages {

namespace {

namespace loc = sf4e::loc;
using sf4e::ui::SelectionStart;

// `value` within the `count` values from 0.
int Clamp(int value, int count)
{
	return std::clamp(value, 0, std::max(1, count) - 1);
}

std::vector<std::string> Names(int count, std::string (*nameOf)(int))
{
	std::vector<std::string> names;
	for (int n = 0; n < count; ++n) names.push_back(nameOf(n));
	return names;
}

// The Floor row's values are the stage's floor choices (roster::FloorChoices: All floors first, then each floor), by
// their place in that list.
int FloorRow(int stage, roster::Floors floors)
{
	const std::vector<roster::Floors> choices = roster::FloorChoices(stage);
	return static_cast<int>(std::find(choices.begin(), choices.end(), floors) - choices.begin());
}

std::string FloorName(int row)
{
	return row == 0 ? std::string(words::kAllFloors) : std::to_string(row); // row n is floor n, counted from 1
}

// A value row Left and Right step, whose Select lists every value; it reads `nameOf(value)` of `count`.
MenuEntry ValueRow(const char* id, std::string label, int value, int count, std::string (*nameOf)(int), const char* group,
	const Rights& rights)
{
	const bool enabled = Changes(id, rights);
	MenuEntry row = sf4e::ui::Value(id, std::move(label), nameOf(value),
		loc::T(enabled ? "selection.adjust_saves" : "selection.locked_detail"), enabled && count > 1);
	sf4e::ui::OfferSteps(row, Names(count, nameOf));
	row.group = group;
	return row;
}

// A row that shows a value and opens a page.
MenuEntry OpensRow(const char* id, std::string label, std::string value, std::string detail, const char* group)
{
	MenuEntry row = sf4e::ui::Value(id, std::move(label), std::move(value), std::move(detail));
	row.adjustable = false;
	row.group = group;
	return row;
}

picks::SfxtFighter& Member(PlayerPick& pick, Slot slot)
{
	return pick.team.*RowsOf(slot).member;
}

const picks::SfxtFighter& Member(const PlayerPick& pick, Slot slot)
{
	return pick.team.*RowsOf(slot).member;
}

Slot Other(Slot slot)
{
	return slot == Slot::Point ? Slot::Partner : Slot::Point;
}

// The board's card for one of its fighters, as Select on it with `marked` would treat it.
MenuEntry FighterCard(int fighter, const PlayerPick& pick, Slot marked, const Rights& rights)
{
	MenuEntry card = sf4e::ui::Row(CardOf(fighter), roster::FighterAt(fighter)->name, std::string(), rights.editable);
	card.key = static_cast<std::uint64_t>(fighter);
	const bool mine = BoardIdOf(pick, marked) == fighter;
	// Taken: another slot the player fills holds the fighter (a player of one fighter has none to swap with).
	const auto& filled = rights.fills.slots;
	const bool taken = std::any_of(filled.begin(), filled.end(),
		[&](const SlotRows& slot) { return slot.slot != marked && BoardIdOf(pick, slot.slot) == fighter; });
	const SlotRows* rows = rights.fills.Of(marked);
	const SlotRows& saving = rows ? *rows : RowsOf(marked);
	card.hint = taken ? words::kSwap : saving.save;
	card.detail = !rights.editable ? loc::T("selection.locked_detail") : taken ? words::kSwaps : mine ? words::kKeeps : saving.saves;
	return card;
}

// A slot's Costume and Colours rows, on the team page and in the board's pane.
MenuEntry CostumeRow(const SlotRows& slot, const picks::SfxtFighter& member, const Rights& rights)
{
	return ValueRow(slot.costume, words::kCostume, member.costume, roster::FighterAt(member.id)->costumes, &CostumeName, slot.name, rights);
}

MenuEntry ColourRow(const SlotRows& slot, const picks::SfxtFighter& member, const Rights& rights)
{
	return ValueRow(slot.colour, words::kColour, member.colour, looks::kColourChoices, &ColourName, slot.name, rights);
}

// The Stage row: Select shows every stage; its detail says who chooses.
MenuEntry StageRow(const PlayerPick& pick, const Rights& rights)
{
	const int stage = StageOf(pick.stage);
	return OpensRow(kStage, loc::T("selection.stage"), stage < 0 ? loc::T("selection.random") : roster::StageAt(stage)->name,
		rights.stageMine ? words::kOpensStages : loc::T("selection.only_p1_stage"), words::kMatch);
}

// A slot's Gems row: Left and Right step the sets the row offers, Select shows every set (the Gems page); the detail
// is the table's rule. A locked pick still shows them.
MenuEntry GemsRow(const SlotRows& slot, const GemRow& row, gems::Choice choice, const Rights& rights)
{
	MenuEntry entry = sf4e::ui::Value(slot.gems, words::kGems, ShownSet(row, choice).name,
		Changes(slot.gems, rights) ? row.rule + words::kShowsSets : std::string(loc::T("selection.locked_detail")));
	entry.adjustable = Changes(slot.gems, rights);
	entry.opens = true;
	entry.hint = words::kChooseSet;
	entry.group = slot.name;
	return entry;
}

// The member's set `delta` options on along the row, held at the ends.
gems::Choice SteppedSet(const GemRow& row, gems::Choice choice, int delta)
{
	if (row.options.empty()) return gems::Choice::None;
	const auto at = std::find_if(row.options.begin(), row.options.end(), [&](const savegems::Option& o) { return o.choice == choice; });
	const int index = at == row.options.end() ? 0 : static_cast<int>(at - row.options.begin());
	return row.options[static_cast<std::size_t>(Clamp(index + delta, static_cast<int>(row.options.size())))].choice;
}

// The team page, on the point's costume.
void OpenTeamPage(MenuNavigation& nav)
{
	nav.Push(kTeam);
	nav.Prefer(kSlots[0].costume);
}

// After a slot is saved on the board: the next slot the player fills is marked, on its card; after the last, the team
// page opens, or a picker opened for it closes.
Outcome AfterSaved(Slot slot, const PlayerPick& saved, MenuNavigation& nav, PickerState& state, const Rights& rights)
{
	Outcome outcome{saved, false};
	if (const SlotRows* next = rights.fills.After(slot)) {
		state.marked = next->slot;
		nav.Prefer(CardOf(saved, next->slot));
	} else if (state.closesOnChoice) {
		outcome.close = true;
	} else {
		state.marked = Slot::Point;
		OpenTeamPage(nav);
	}
	return outcome;
}

// A slot's Gems row and the Stage row open their pages from the board's pane and the team page alike; false for any
// other entry.
bool OpenedPage(const std::string& id, MenuNavigation& nav, const PlayerPick& pick)
{
	if (const std::optional<Slot> slot = GemsSlotOf(id)) {
		gemchoice::Open(nav, *slot, pick);
		return true;
	}
	if (id != kStage) return false;
	nav.Push(kStagePage);
	nav.Prefer(StageCardOf(pick.stage));
	return true;
}

Outcome AnswerBoard(const std::string& id, MenuNavigation& nav, PickerState& state, const PlayerPick& pick, const Rights& rights,
	const Looks& looks)
{
	if (OpenedPage(id, nav, pick)) return {};
	for (const SlotRows& slot : rights.fills.slots) {
		if (id != slot.card) continue;
		state.marked = slot.slot;
		nav.Prefer(CardOf(pick, slot.slot));
		return {};
	}
	if (id == kTeamButton) {
		OpenTeamPage(nav);
		return {};
	}
	const std::optional<PlayerPick> picked = PickedOn(pick, state.marked, id, looks, rights);
	return picked ? AfterSaved(state.marked, *picked, nav, state, rights) : Outcome{};
}

Outcome AnswerTeam(const std::string& id, MenuNavigation& nav, PickerState& state, const PlayerPick& pick, const Rights& rights)
{
	if (OpenedPage(id, nav, pick)) return {};
	for (const SlotRows& slot : kSlots) {
		if (id == slot.customize && rights.editable) return {std::nullopt, false, slot.slot};
		if (id != slot.fighter) continue;
		nav.Home();
		state.marked = slot.slot;
		nav.Prefer(CardOf(pick, slot.slot));
		return {};
	}
	return {std::nullopt, id == kDone};
}

Outcome AnswerStage(const std::string& id, MenuNavigation& nav, const PickerState& state, const PlayerPick& pick, const Rights& rights)
{
	const std::optional<int> stage = sf4e::ui::RowKey<int>(id, kStageCard);
	if (!rights.editable || !rights.stageMine || (!stage && id != kRandomStageCard)) return {};
	PlayerPick chosen = pick;
	// A stage keeps its floor choice when it is the one already chosen; another starts with all its floors.
	chosen.stage = !stage ? catalog::kRandomStage : StageOf(pick.stage) == *stage ? pick.stage : roster::StageChoice(*stage, roster::Floors::All());
	const bool close = state.closesOnChoice && state.startPage == kStagePage;
	if (!close) nav.Return();
	return {chosen, close};
}

// Left and Right on a value row of the team page or the board's pane; none for another row.
std::optional<PlayerPick> Stepped(const MenuAction& action, PlayerPick pick, const GemRows& gemRows)
{
	for (const SlotRows& slot : kSlots) {
		picks::SfxtFighter& member = pick.team.*slot.member;
		if (action.id == slot.costume) member.costume = Clamp(member.costume + action.delta, roster::FighterAt(member.id)->costumes);
		else if (action.id == slot.colour) return WithColourStep(pick, slot.slot, action.delta);
		else if (action.id == slot.gems) member.gems = SteppedSet(gemRows[SlotIndex(slot.slot)], member.gems, action.delta);
		else continue;
		return pick;
	}
	const std::optional<roster::StageFloor> place = roster::StageFloorOf(pick.stage);
	if (action.id != kFloor || !place) return std::nullopt;
	const std::vector<roster::Floors> choices = roster::FloorChoices(place->stage);
	if (choices.size() < 2) return std::nullopt; // a one-floor stage has no Floor row
	const int row = Clamp(FloorRow(place->stage, place->floors) + action.delta, static_cast<int>(choices.size()));
	pick.stage = roster::StageChoice(place->stage, choices[static_cast<std::size_t>(row)]);
	return pick;
}

} // namespace

const SlotRows* Fills::Of(Slot slot) const
{
	const auto at = std::find_if(slots.begin(), slots.end(), [slot](const SlotRows& rows) { return rows.slot == slot; });
	return at == slots.end() ? nullptr : &*at;
}

const SlotRows* Fills::After(Slot slot) const
{
	const auto at = std::find_if(slots.begin(), slots.end(), [slot](const SlotRows& rows) { return rows.slot == slot; });
	return at == slots.end() || at + 1 == slots.end() ? nullptr : &*(at + 1);
}

std::string FilledName(const PlayerPick& pick, const Fills& fills)
{
	std::string name;
	for (const SlotRows& slot : fills.slots) name += (name.empty() ? "" : " & ") + NameOf(pick, slot.slot);
	return name;
}

const SlotRows& RowsOf(Slot slot)
{
	return kSlots[SlotIndex(slot)];
}

std::optional<Slot> SlotOfRow(std::string_view id)
{
	for (const SlotRows& slot : kSlots)
		if (id == slot.fighter || id == slot.costume || id == slot.colour || id == slot.customize || id == slot.gems) return slot.slot;
	return std::nullopt;
}

std::optional<Slot> GemsSlotOf(std::string_view id)
{
	for (const SlotRows& slot : kSlots)
		if (id == slot.gems) return slot.slot;
	return std::nullopt;
}

bool IsGemsRow(std::string_view id)
{
	return GemsSlotOf(id).has_value();
}

const savegems::Option& ShownSet(const GemRow& row, gems::Choice choice)
{
	static const savegems::Option none{gems::Choice::None, "No gems"};
	const auto at = std::find_if(row.options.begin(), row.options.end(), [&](const savegems::Option& o) { return o.choice == choice; });
	return at != row.options.end() ? *at : row.options.empty() ? none : row.options.front();
}

std::string CostumeName(int costume)
{
	return roster::CostumeName(costume);
}

std::string ColourName(int colour)
{
	return looks::ColourName(colour);
}

std::string LookName(const picks::SfxtFighter& member)
{
	return CostumeName(member.costume) + " · " + ColourName(member.colour);
}

int EditSlotOf(const picks::SfxtFighter& member)
{
	return looks::CustomSlotOf(member.colour).value_or(0);
}

PlayerPick WithEditedColours(PlayerPick pick, int fighter, int costume, int slot)
{
	for (const SlotRows& rows : kSlots) {
		picks::SfxtFighter& member = pick.team.*rows.member;
		if (member.id != fighter || costume < 0 || costume >= roster::FighterAt(fighter)->costumes || slot < 0 ||
			slot >= looks::kCustomSlots)
			continue;
		member.costume = costume;
		member.colour = looks::CustomColour(slot);
	}
	return pick;
}

art::Board WithRandom(art::Board board)
{
	const bool placed = std::any_of(board.cells.begin(), board.cells.end(), [](const art::BoardCell& c) { return c.id == art::kRandomCell; });
	if (placed) return board;
	const int columns = std::max(1, board.columns);
	int next = 0;
	for (const art::BoardCell& cell : board.cells) next = std::max(next, cell.row * columns + cell.column + 1);
	board.cells.push_back({next / columns, next % columns, art::kRandomCell});
	board.columns = columns;
	board.rows = std::max(board.rows, next / columns + 1);
	return board;
}

art::Board BoardFor(Whose whose, art::Board board)
{
	if (RulesOf(whose).random) return WithRandom(std::move(board));
	// The game's own layout has a Random cell ("?"): a pick that is never Random has no card there.
	std::erase_if(board.cells, [](const art::BoardCell& c) { return c.id == art::kRandomCell; });
	return board;
}

Rights RightsOf(Whose whose, bool editable, bool roomStage, const Fills& fills)
{
	return {editable, RulesOf(whose).stage && roomStage, fills};
}

std::string CardOf(int boardId)
{
	return boardId == art::kRandomCell ? std::string(kRandomCard) : kFighterCard + std::to_string(boardId);
}

int BoardIdOf(const PlayerPick& pick, Slot slot)
{
	return slot == Slot::Point && pick.random ? art::kRandomCell : Member(pick, slot).id;
}

std::string CardOf(const PlayerPick& pick, Slot slot)
{
	return CardOf(BoardIdOf(pick, slot));
}

std::string NameOf(const PlayerPick& pick, Slot slot)
{
	const char* name = roster::FighterAt(Member(pick, slot).id)->name;
	return BoardIdOf(pick, slot) == art::kRandomCell ? loc::Tf("selection.random_fighter", name) : std::string(name);
}

std::optional<PlayerPick> PickedOn(const PlayerPick& pick, Slot marked, const std::string& card, const Looks& looks, const Rights& rights)
{
	if (!rights.editable) return std::nullopt;
	if (card == kRandomCard) {
		if (marked != Slot::Point) return std::nullopt;
		PlayerPick random = pick;
		random.random = true;
		return random;
	}
	const std::optional<int> fighter = sf4e::ui::RowKey<int>(card, kFighterCard);
	if (!fighter || !roster::FighterAt(*fighter)) return std::nullopt;
	return WithFighter(pick, marked, *fighter, looks);
}

// Right off the end of each of the board's rows enters the pane at `head`, not at whichever of the pane's rows is
// level with the tile: Left and Right on those rows step their values, so a player who came in on one would change a
// costume on the way back.
void LinkRowEnds(std::vector<MenuEntry>& cards, const art::Board& board, const char* head)
{
	std::vector<std::size_t> last(static_cast<std::size_t>(board.rows), cards.size());
	for (std::size_t i = 0; i < board.cells.size(); ++i) {
		std::size_t& end = last[static_cast<std::size_t>(board.cells[i].row)];
		if (end == cards.size() || board.cells[i].column > board.cells[end].column) end = i;
	}
	for (const std::size_t end : last)
		if (end < cards.size()) cards[end].right = head;
}

std::vector<MenuEntry> BoardEntries(const art::Board& board, const PlayerPick& pick, Slot marked, const Rights& rights)
{
	std::vector<MenuEntry> cards;
	for (const art::BoardCell& cell : board.cells) {
		if (cell.id != art::kRandomCell) {
			cards.push_back(FighterCard(cell.id, pick, marked, rights));
			continue;
		}
		const bool point = marked == Slot::Point;
		MenuEntry random = sf4e::ui::Row(kRandomCard, loc::T("selection.random"),
			!rights.editable ? loc::T("selection.locked_detail") : point ? words::kRandomPoint : words::kRandomPointOnly,
			rights.editable && point);
		random.hint = words::kSavePoint;
		cards.push_back(std::move(random));
	}
	// The pane is entered at the head of the slot the board fills (the first, where the marked slot is not this player's).
	const SlotRows* filling = rights.fills.Of(marked);
	LinkRowEnds(cards, board, (filling ? *filling : rights.fills.slots.front()).card);
	return cards;
}

std::vector<MenuEntry> PaneEntries(const PlayerPick& shown, const Rights& rights, const GemRows& gemRows)
{
	std::vector<MenuEntry> entries;
	for (const SlotRows& slot : rights.fills.slots) {
		const picks::SfxtFighter& member = Member(shown, slot.slot);
		MenuEntry head = sf4e::ui::Row(slot.card, slot.name, words::kMarksSlot);
		head.value = NameOf(shown, slot.slot);
		entries.push_back(std::move(head));
		entries.push_back(CostumeRow(slot, member, rights));
		entries.push_back(ColourRow(slot, member, rights));
		entries.push_back(GemsRow(slot, gemRows[SlotIndex(slot.slot)], member.gems, rights));
	}
	entries.push_back(StageRow(shown, rights));
	entries.push_back(sf4e::ui::Row(kTeamButton, rights.fills.teamButton, rights.fills.teamButtonDetail));
	return entries;
}

sf4e::ui::MenuRect BoardGeometry::Tile(const art::BoardCell& cell) const
{
	const float x = left + static_cast<float>(cell.column) * pitch, y = top + static_cast<float>(cell.row) * pitch;
	return {x, y, x + tile, y + tile};
}

BoardGeometry FitBoard(const art::Board& board, float x, float y, float width, float height, float gap)
{
	const float columns = static_cast<float>(std::max(1, board.columns)), rows = static_cast<float>(std::max(1, board.rows));
	BoardGeometry geometry;
	geometry.pitch = std::floor(std::min((width + gap) / columns, (height + gap) / rows));
	geometry.tile = geometry.pitch - gap;
	geometry.left = std::floor(x + (width - (columns * geometry.pitch - gap)) * .5f);
	geometry.top = std::floor(y + (height - (rows * geometry.pitch - gap)) * .5f);
	return geometry;
}

PaneLayout LayOutPane(sf4e::ui::MenuRect pane, std::span<const SlotRows> filled, float scale)
{
	// The pane's measures, unscaled: a slot's head and each of its three rows, the room a block keeps under them, the
	// Stage row, the button, and the gap after a block and after the Stage row.
	constexpr float kHead = 56, kRow = 30, kBlockFoot = 6, kStageRow = 60, kButton = 48, kGap = 10;
	constexpr float kBlock = kHead + 3 * kRow + kBlockFoot;
	const float button = pane.y1 - kButton * scale;
	// Everything above the button gives way in height together where the pane is short.
	const float wanted = (static_cast<float>(filled.size()) * (kBlock + kGap) + kStageRow + kGap) * scale;
	const float unit = scale * std::min(1.f, (button - pane.y0) / wanted);
	float y = pane.y0;
	const auto cut = [&](float height) {
		const sf4e::ui::MenuRect box{pane.x0, std::floor(y), pane.x1, std::floor(y + height * unit)};
		y += height * unit;
		return box;
	};
	PaneLayout layout;
	for (const SlotRows& slot : filled) {
		const sf4e::ui::MenuRect block{pane.x0, std::floor(y), pane.x1, std::floor(y + kBlock * unit)};
		layout.slots.push_back({slot, block, cut(kHead), cut(kRow), cut(kRow), cut(kRow)});
		y += (kBlockFoot + kGap) * unit;
	}
	layout.stage = cut(kStageRow);
	layout.button = {pane.x0, button, pane.x1, pane.y1};
	return layout;
}

const char* BadgeOf(const std::string& card, const PlayerPick& pick, std::span<const SlotRows> filled)
{
	for (const SlotRows& slot : filled)
		if (card == CardOf(pick, slot.slot)) return slot.badge;
	return nullptr;
}

bool Changes(std::string_view id, const Rights& rights)
{
	return rights.editable && (id != kFloor || rights.stageMine);
}

std::vector<MenuEntry> TeamRows(const PlayerPick& pick, const Rights& rights, const GemRows& gemRows)
{
	std::vector<MenuEntry> rows;
	for (const SlotRows& slot : rights.fills.slots) {
		const picks::SfxtFighter& member = Member(pick, slot.slot);
		rows.push_back(OpensRow(slot.fighter, loc::T("selection.fighter"), NameOf(pick, slot.slot), words::kOpensBoard, slot.name));
		rows.push_back(CostumeRow(slot, member, rights));
		rows.push_back(ColourRow(slot, member, rights));
		MenuEntry customize = sf4e::ui::Row(slot.customize, words::kCustomize,
			rights.editable ? words::kCustomizeDetail : words::kCustomizeLocked, rights.editable);
		customize.group = slot.name;
		rows.push_back(std::move(customize));
		rows.push_back(GemsRow(slot, gemRows[SlotIndex(slot.slot)], member.gems, rights));
	}
	rows.push_back(StageRow(pick, rights));
	const int stage = StageOf(pick.stage);
	if (const std::size_t floors = stage >= 0 ? roster::FloorChoices(stage).size() : 0; floors > 1) {
		rows.push_back(ValueRow(kFloor, words::kFloor, FloorRow(stage, roster::StageFloorOf(pick.stage)->floors), static_cast<int>(floors),
			&FloorName, words::kMatch, rights));
	}

	rows.push_back(sf4e::ui::Row(kDone, loc::T("keyboard.done"), loc::T("selection.status_editable")));
	return rows;
}

std::vector<int> StageOrder(const art::Board& stageBoard)
{
	std::vector<art::BoardCell> cells = stageBoard.cells;
	std::stable_sort(cells.begin(), cells.end(),
		[](const art::BoardCell& a, const art::BoardCell& b) { return std::tie(a.row, a.column) < std::tie(b.row, b.column); });
	std::vector<int> order;
	for (const art::BoardCell& cell : cells)
		if (roster::StageAt(cell.id) && std::find(order.begin(), order.end(), cell.id) == order.end()) order.push_back(cell.id);
	for (int stage = 0; stage < roster::StageCount(); ++stage)
		if (std::find(order.begin(), order.end(), stage) == order.end()) order.push_back(stage);
	return order;
}

std::vector<MenuEntry> StageCards(const std::vector<int>& order, const Rights& rights)
{
	const bool choosable = rights.editable && rights.stageMine;
	const std::string detail = !rights.editable ? loc::T("selection.locked_detail") :
		!rights.stageMine ? loc::T("selection.only_p1_stage") : loc::T("selection.status_editable");
	std::vector<MenuEntry> cards{sf4e::ui::Row(kRandomStageCard, loc::T("selection.random"), detail, choosable)};
	for (const int stage : order) {
		MenuEntry card = sf4e::ui::Row(StageCardOf(roster::StageChoice(stage, roster::Floors::All())), roster::StageAt(stage)->name, detail, choosable);
		card.key = static_cast<std::uint64_t>(stage);
		cards.push_back(std::move(card));
	}
	return cards;
}

std::string StageCardOf(std::int64_t choice)
{
	const int stage = StageOf(choice);
	return stage < 0 ? std::string(kRandomStageCard) : kStageCard + std::to_string(stage);
}

int StageOf(std::int64_t choice)
{
	const std::optional<roster::StageFloor> place = roster::StageFloorOf(choice);
	return place ? place->stage : -1;
}

PlayerPick WithFighter(PlayerPick pick, Slot slot, int fighter, const Looks& looks)
{
	picks::SfxtFighter& mine = Member(pick, slot);
	picks::SfxtFighter& other = Member(pick, Other(slot));
	if (other.id == fighter) std::swap(mine, other);
	else if (mine.id != fighter) mine = LookIn(looks, fighter);
	if (slot == Slot::Point) pick.random = false;
	return pick;
}

PlayerPick WithColourStep(PlayerPick pick, Slot slot, int delta)
{
	picks::SfxtFighter& member = Member(pick, slot);
	member.colour = Clamp(member.colour + delta, looks::kColourChoices);
	return pick;
}

PlayerPick WithPartnerStep(const PlayerPick& pick, int delta, const Looks& looks)
{
	std::vector<int> others;
	for (int id = 0; id < roster::FighterCount(); ++id)
		if (id != pick.team.point.id) others.push_back(id);
	int next = pick.team.partner.id;
	sf4e::ui::Step(next, others, delta);
	return WithFighter(pick, Slot::Partner, next, looks);
}

Outcome Answer(const MenuAction& action, const std::string& screen, MenuNavigation& nav, PickerState& state,
	const PlayerPick& pick, const Rights& rights, const Looks& looks, const GemRows& gemRows)
{
	// Opened for one change, Back from the page it opened on goes back to where it came from; from the board, the root,
	// the menu itself hands Close.
	if (action.kind == MenuAction::Close || (action.kind == MenuAction::Returned && screen == state.startPage)) return {std::nullopt, true};
	// Left and Right step a value row wherever it is listed (Stepped knows the rows by their ids).
	if (action.kind == MenuAction::Adjust && Changes(action.id, rights)) return {Stepped(action, pick, gemRows), false};
	if (action.kind != MenuAction::Activate) return {};
	if (screen == kBoard) return AnswerBoard(action.id, nav, state, pick, rights, looks);
	if (screen == kTeam) return AnswerTeam(action.id, nav, state, pick, rights);
	if (screen == kStagePage) return AnswerStage(action.id, nav, state, pick, rights);
	return {};
}

void Open(SelectionStart start, const PlayerPick& pick, MenuNavigation& nav, PickerState& state)
{
	nav.Home();
	state = {};
	switch (start) {
	case SelectionStart::Board:
	case SelectionStart::Roster:
		state.closesOnChoice = start == SelectionStart::Roster;
		nav.Prefer(CardOf(pick, Slot::Point));
		return;
	case SelectionStart::LookUltra:
	case SelectionStart::Ultras:
		state.marked = Slot::Partner;
		state.closesOnChoice = true;
		nav.Prefer(CardOf(pick, Slot::Partner));
		return;
	case SelectionStart::Costumes:
		OpenTeamPage(nav);
		state.startPage = kTeam;
		return;
	case SelectionStart::Options: // the room bar's Gems button: the Gems page over the team page, on the point's row
		OpenTeamPage(nav);
		nav.Prefer(kSlots[0].gems);
		gemchoice::Open(nav, Slot::Point, pick);
		state.startPage = gemchoice::kPage;
		return;
	case SelectionStart::Stage:
		nav.Push(kTeam);
		nav.Prefer(kStage);
		nav.Push(kStagePage);
		nav.Prefer(StageCardOf(pick.stage));
		state.startPage = kStagePage;
		state.closesOnChoice = true;
		return;
	}
}

} // namespace sfxte::pickpages
