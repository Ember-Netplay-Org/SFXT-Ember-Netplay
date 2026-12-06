// SFxT's gem editor pages (SfxtGemPages.hxx).
#include "ember/SfxtGemPages.hxx"

#include "common/Localization.hxx"
#include "ui/MenuRows.hxx"
#include "ui/RowId.hxx"

#include <algorithm>
#include <array>
#include <map>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace sfxte::gempages {

namespace {

namespace loc = sf4e::loc;

// Ember's words on the pages (the gems' own come from the game's files): English, as the product's overlay is for now.
namespace lines {
constexpr const char* kSetGroup = "Set";
constexpr const char* kGemsGroup = "Gems";
constexpr const char* kMoreGroup = "More";
constexpr const char* kName = "Name";
constexpr const char* kGem = "Gem ";
constexpr const char* kEmpty = "Empty";
constexpr const char* kEmptyDetail = "Takes the gem out. The gems after it move up.";
constexpr const char* kChooseDetail = "Select chooses a gem for this place.";
constexpr const char* kMovesUp = " Emptying it moves the gems after it up.";
constexpr const char* kFillFirst = "Fill the place before it first.";
constexpr const char* kAll = "All";
constexpr const char* kNumber = "No. ";
constexpr const char* kDone = "Done";
constexpr const char* kDoneDetail = "Back to your sets. Every change is already saved.";
constexpr const char* kNameDetail = "Name this set. Changes are saved as you make them.";
constexpr const char* kSearch = "Search gems";
constexpr const char* kSearchDetail = "Type part of a gem's name, what it does or what sets it off.";
constexpr const char* kSavedTo = "Saved to ";
constexpr const char* kClear = "Clear this set";
constexpr const char* kClearDetail = "Empties this set and its name.";
constexpr const char* kCleared = " cleared.";
constexpr const char* kUnknownGem = "Not a gem this game has.";
constexpr const char* kTwiceAlready = "This set has it twice already.";
constexpr const char* kKindTwice = "This set has two of its kind already.";
constexpr const char* kThreeGems = "A set holds three gems.";
} // namespace lines

// The longest search the list takes, in bytes.
constexpr std::size_t kSearchBytes = 40;

std::string OverCost(const GemSet& set, int place, std::uint16_t id)
{
	const int needs = gems::CostOf({id, gems::kNoGem, gems::kNoGem, gems::kNoGem, gems::kNoGem});
	const int free = std::max(0, gems::kMaxUnitCost - gems::CostOf(WithGem(set, place, gems::kNoGem).unit));
	return "Needs " + std::to_string(needs) + (needs == 1 ? " slot; " : " slots; ") + std::to_string(free) + " free.";
}

// The name as typed, without spaces at its ends (the store cuts it to kGemSetNameBytes, SetGemSet).
std::string Trimmed(std::string_view text)
{
	const std::size_t first = text.find_first_not_of(' ');
	if (first == std::string_view::npos) return {};
	return std::string(text.substr(first, text.find_last_not_of(' ') - first + 1));
}

// A row that shows a value and opens a page: Select only.
MenuEntry ShownValue(std::string id, std::string label, std::string value, std::string detail, bool enabled, const char* group)
{
	MenuEntry row = sf4e::ui::Value(std::move(id), std::move(label), std::move(value), std::move(detail), enabled);
	row.adjustable = false;
	if (group) row.group = group;
	return row;
}

MenuEntry PlaceRow(int place, const GemSet& set, const gemtext::Words& words, bool editable)
{
	const gems::GemRecord* gem = gems::Find(GemAt(set, place));
	const std::optional<gemtext::GemSheet> sheet = gem ? std::optional(gemtext::SheetOf(*gem, words)) : std::nullopt;
	const int filled = Filled(set);
	const bool reachable = place <= filled;
	const std::string detail = !editable ? std::string(loc::T("selection.locked_detail")) :
		!reachable ? std::string(lines::kFillFirst) :
		!sheet ? std::string(lines::kChooseDetail) :
		place + 1 < filled ? sheet->condition + lines::kMovesUp : sheet->condition;
	MenuEntry row = ShownValue(PlaceRowOf(place), lines::kGem + std::to_string(place + 1),
		sheet ? sheet->name : std::string(lines::kEmpty), detail, editable && reachable, lines::kGemsGroup);
	row.key = static_cast<std::uint64_t>(place);
	return row;
}

MenuEntry GemCard(const ListedGem& gem, const Editing& editing, const GemSet& set, bool editable)
{
	const std::optional<std::string> refusal = Refusal(set, editing.place, gem.id);
	const std::string said = refusal ? *refusal : gem.effect + gemtext::kSeparator + gem.condition;
	const std::string detail = editable ? said : std::string(loc::T("selection.locked_detail"));
	MenuEntry card = sf4e::ui::Row(CardOf(gem.id), gem.name, detail, editable && !refusal);
	card.group = gem.group;
	card.key = gem.id;
	card.quiet = refusal.has_value();
	return card;
}

Outcome AnswerSets(const MenuAction& action, MenuNavigation& nav, Editing& editing, const GemSet& set, bool editable)
{
	if (!editable) return {};
	if (action.kind == MenuAction::TextAccepted && action.id == kNameRow) {
		GemSet named = set;
		named.name = Trimmed(action.text);
		return {std::move(named)};
	}
	if (action.kind != MenuAction::Activate) return {};
	if (const std::optional<int> place = PlaceOfRow(action.id)) {
		editing.place = *place;
		editing.category.reset();
		editing.search.clear();
		nav.Push(kListPage);
		nav.Prefer(CardOf(GemAt(set, *place)));
		return {};
	}
	if (action.id == kClearRow) return {GemSet{}, OwnSetLabel(editing.set) + lines::kCleared};
	return {};
}

// A tab of the list: All (no category) or one category.
struct Tab {
	std::optional<int> category;
};

// The tab an id names; none for an id that is no tab.
std::optional<Tab> TabNamed(std::string_view id)
{
	if (id == kAllTab) return Tab{};
	const std::optional<int> category = sf4e::ui::RowKey<int>(id, kCategoryTab);
	if (!category || *category >= gemtext::kCategories) return std::nullopt;
	return Tab{category};
}

// The list moved to the tab `category`: the focus stays on a gem the tab shows, else goes to Empty.
void ShowTab(MenuNavigation& nav, Editing& editing, std::optional<int> category)
{
	editing.category = category;
	const std::optional<std::uint16_t> focused = GemOfCard(nav.Focus());
	if (category && (!focused || gemtext::CategoryOf(*gems::Find(*focused)) != *category)) nav.Prefer(kEmptyCard);
}

Outcome AnswerList(const MenuAction& action, MenuNavigation& nav, Editing& editing, const GemSet& set, bool editable)
{
	if (action.kind == MenuAction::Shortcut) {
		if (const std::optional<Tab> tab = TabNamed(action.id)) ShowTab(nav, editing, tab->category);
		return {.search = action.id.empty() && action.delta == sf4e::ui::MenuInput::Options};
	}
	if (action.kind == MenuAction::TextAccepted && action.id == kSearchRow) {
		editing.search = Trimmed(action.text);
		return {};
	}
	if (!editable || action.kind != MenuAction::Activate) return {};
	const std::optional<std::uint16_t> id = action.id == kEmptyCard ? std::optional<std::uint16_t>(gems::kNoGem) : GemOfCard(action.id);
	if (!id) return {};
	if (const std::optional<std::string> refusal = Refusal(set, editing.place, *id)) return {std::nullopt, *refusal};
	const GemSet filled = WithGem(set, editing.place, *id);
	// A gem put in goes on to the next empty place; Empty, and a full set, stay on the place.
	const int next = Filled(filled);
	nav.Return();
	nav.Prefer(PlaceRowOf(*id != gems::kNoGem && next < kPlaces ? next : editing.place));
	return {filled};
}

// `text` in lower case (the game's words are English: ASCII letters fold, the rest stays).
std::string Folded(std::string_view text)
{
	std::string folded(text);
	std::transform(folded.begin(), folded.end(), folded.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
	return folded;
}

} // namespace

int Filled(const GemSet& set)
{
	int filled = 0;
	while (filled < kPlaces && GemAt(set, filled) != gems::kNoGem) ++filled;
	return filled;
}

std::uint16_t GemAt(const GemSet& set, int place)
{
	return place >= 0 && place < kPlaces ? set.unit[static_cast<std::size_t>(place)] : gems::kNoGem;
}

GemSet WithGem(GemSet set, int place, std::uint16_t id)
{
	if (place < 0 || place >= kPlaces) return set;
	set.unit[static_cast<std::size_t>(place)] = id;
	set.unit = gems::Packed(set.unit);
	return set;
}

std::optional<std::string> Refusal(const GemSet& set, int place, std::uint16_t id)
{
	if (id == gems::kNoGem) return std::nullopt;
	switch (gems::Check(WithGem(set, place, id).unit)) {
	case gems::UnitProblem::None: return std::nullopt;
	case gems::UnitProblem::OverCost: return OverCost(set, place, id);
	case gems::UnitProblem::SameGemThrice: return std::string(lines::kTwiceAlready);
	case gems::UnitProblem::AssistFamilyThrice: return std::string(lines::kKindTwice);
	case gems::UnitProblem::TooManyGems: return std::string(lines::kThreeGems);
	case gems::UnitProblem::UnknownGem:
	case gems::UnitProblem::NotPacked: return std::string(lines::kUnknownGem);
	}
	return std::string(lines::kUnknownGem);
}

std::vector<MenuEntry> SetRows(const GemSet& set, const gemtext::Words& words, bool editable)
{
	std::vector<MenuEntry> rows;
	MenuEntry name = sf4e::ui::TextRow(kNameRow, lines::kName, set.name, kGemSetNameBytes, editable);
	name.detail = lines::kNameDetail;
	name.userText = true;
	name.group = lines::kSetGroup;
	rows.push_back(std::move(name));
	for (int place = 0; place < kPlaces; ++place) rows.push_back(PlaceRow(place, set, words, editable));
	MenuEntry done = sf4e::ui::Row(kDoneRow, lines::kDone, lines::kDoneDetail);
	done.group = lines::kMoreGroup;
	rows.push_back(std::move(done));
	MenuEntry clear = sf4e::ui::ConfirmRow(kClearRow, lines::kClear, lines::kClearDetail, editable && set != GemSet{});
	clear.group = lines::kMoreGroup;
	rows.push_back(std::move(clear));
	return rows;
}

bool Leaves(const MenuAction& action)
{
	return action.kind == MenuAction::Returned || (action.kind == MenuAction::Activate && action.id == kDoneRow);
}

std::string SavedLine(int set, const GemSet& saved)
{
	const std::string label = OwnSetLabel(set);
	return lines::kSavedTo + (saved.name.empty() ? label : label + gemtext::kSeparator + saved.name) + ".";
}

std::vector<ListedGem> Listed(const gemtext::Words& words)
{
	// Each gem with what may still tell it from another of the same name, effect and condition: its cost, then its number.
	struct Telling {
		ListedGem gem;
		int number = 0;
		std::array<std::string, 2> more;
	};
	std::vector<Telling> tellings;
	for (const gems::GemRecord& gem : gems::All()) {
		if (!gems::InGemMenu(gem)) continue;
		const int category = gemtext::CategoryOf(gem);
		gemtext::GemSheet sheet = gemtext::SheetOf(gem, words);
		std::string effect;
		for (const gemtext::GemLine& line : sheet.effects) effect += (effect.empty() ? "" : gemtext::kSeparator) + line.text;
		if (!sheet.duration.empty()) effect += (effect.empty() ? "" : gemtext::kSeparator) + sheet.duration;
		const std::string group = gemtext::CategoryName(category, words);
		std::string folded = Folded(sheet.name + "\n" + effect + "\n" + sheet.condition + "\n" + sheet.penalty + "\n" + group);
		tellings.push_back({{gem.id, category, std::move(sheet.name), std::move(effect), std::move(sheet.condition), group, std::move(folded)},
			gem.number, {std::move(sheet.slots), lines::kNumber + std::to_string(gem.number)}});
	}
	std::ranges::sort(tellings, [](const Telling& a, const Telling& b) {
		return std::tie(a.gem.category, a.gem.name, a.number) < std::tie(b.gem.category, b.gem.name, b.number);
	});
	for (std::size_t part = 0; part < std::tuple_size_v<decltype(Telling::more)>; ++part) {
		std::map<std::tuple<std::string, std::string, std::string>, int> seen;
		const auto read = [](const Telling& t) { return std::tuple(t.gem.name, t.gem.effect, t.gem.condition); };
		for (const Telling& t : tellings) ++seen[read(t)];
		for (Telling& t : tellings)
			if (seen[read(t)] > 1 && !t.more[part].empty()) t.gem.effect += gemtext::kSeparator + t.more[part];
	}
	std::vector<ListedGem> listed;
	listed.reserve(tellings.size());
	for (Telling& t : tellings) listed.push_back(std::move(t.gem));
	return listed;
}

const ListedGem* ListedOf(const std::vector<ListedGem>& listed, std::uint16_t id)
{
	const auto found = std::ranges::find(listed, id, &ListedGem::id);
	return found == listed.end() ? nullptr : &*found;
}

std::string_view Query(const Editing& editing, const MenuNavigation& nav)
{
	return nav.EditingId() == kSearchRow ? std::string_view(nav.Draft()) : std::string_view(editing.search);
}

bool Matches(const ListedGem& gem, std::string_view query)
{
	const std::string words = Folded(query);
	for (std::size_t at = words.find_first_not_of(' '); at != std::string::npos; at = words.find_first_not_of(' ', at)) {
		const std::size_t end = (std::min)(words.find(' ', at), words.size());
		if (gem.folded.find(std::string_view(words).substr(at, end - at)) == std::string::npos) return false;
		at = end;
	}
	return true;
}

std::vector<MenuEntry> ListRows(const Editing& editing, const GemSet& set, const std::vector<ListedGem>& listed, std::string_view query,
	bool editable)
{
	MenuEntry search = sf4e::ui::TextRow(kSearchRow, lines::kSearch, editing.search, kSearchBytes);
	search.detail = lines::kSearchDetail;
	search.userText = true;
	std::vector<MenuEntry> rows{std::move(search), sf4e::ui::Row(kEmptyCard, lines::kEmpty,
		editable ? lines::kEmptyDetail : loc::T("selection.locked_detail"), editable)};
	rows.reserve(listed.size() + 2);
	for (const ListedGem& gem : listed)
		if ((!editing.category || gem.category == *editing.category) && Matches(gem, query)) rows.push_back(GemCard(gem, editing, set, editable));
	return rows;
}

std::vector<std::pair<std::string, std::string>> ListTabs(const gemtext::Words& words)
{
	std::vector<std::pair<std::string, std::string>> tabs{{kAllTab, lines::kAll}};
	for (int category = 0; category < gemtext::kCategories; ++category)
		tabs.emplace_back(kCategoryTab + std::to_string(category), gemtext::CategoryName(category, words));
	return tabs;
}

int TabOf(const Editing& editing)
{
	return editing.category ? *editing.category + 1 : 0;
}

std::string PlaceRowOf(int place)
{
	return kPlaceRow + std::to_string(place);
}

std::optional<int> PlaceOfRow(std::string_view id)
{
	const std::optional<int> place = sf4e::ui::RowKey<int>(id, kPlaceRow);
	return place && *place < kPlaces ? place : std::nullopt;
}

std::string CardOf(std::uint16_t id)
{
	return id == gems::kNoGem ? std::string(kEmptyCard) : kGemCard + std::to_string(id);
}

std::optional<std::uint16_t> GemOfCard(std::string_view card)
{
	const std::optional<std::uint16_t> id = sf4e::ui::RowKey<std::uint16_t>(card, kGemCard);
	return id && gems::Find(*id) ? id : std::nullopt;
}

void Open(MenuNavigation& nav, Editing& editing, int fighter, int set)
{
	editing = {fighter, set, 0, std::nullopt, {}};
	nav.Push(kSetsPage);
	nav.Prefer(PlaceRowOf(0));
}

Outcome Answer(const MenuAction& action, const std::string& screen, MenuNavigation& nav, Editing& editing, const GemSet& set,
	bool editable)
{
	if (screen == kSetsPage) return AnswerSets(action, nav, editing, set, editable);
	if (screen == kListPage) return AnswerList(action, nav, editing, set, editable);
	return {};
}

} // namespace sfxte::gempages
