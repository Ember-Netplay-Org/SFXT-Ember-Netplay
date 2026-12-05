// SFxT's gem editor pages (SfxtGemPages.hxx).
#include "ember/SfxtGemPages.hxx"

#include "common/Localization.hxx"
#include "ui/MenuRows.hxx"
#include "ui/RowId.hxx"

#include <algorithm>
#include <array>
#include <map>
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
constexpr const char* kClear = "Clear this set";
constexpr const char* kClearDetail = "Empties this set and its name.";
constexpr const char* kCleared = " cleared.";
constexpr const char* kUnknownGem = "Not a gem this game has.";
constexpr const char* kTwiceAlready = "This set has it twice already.";
constexpr const char* kKindTwice = "This set has two of its kind already.";
constexpr const char* kThreeGems = "A set holds three gems.";
} // namespace lines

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

// A row that shows a value and opens a page, or a list's gem: Select only.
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
	const std::string& said = refusal ? *refusal : gem.tells;
	const std::string detail = editable ? said : std::string(loc::T("selection.locked_detail"));
	MenuEntry card = ShownValue(CardOf(gem.id), gem.name, said, detail, editable && !refusal, nullptr);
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
	name.userText = true;
	name.group = lines::kSetGroup;
	rows.push_back(std::move(name));
	for (int place = 0; place < kPlaces; ++place) rows.push_back(PlaceRow(place, set, words, editable));
	MenuEntry clear = sf4e::ui::ConfirmRow(kClearRow, lines::kClear, lines::kClearDetail, editable && set != GemSet{});
	clear.group = lines::kMoreGroup;
	rows.push_back(std::move(clear));
	return rows;
}

std::vector<ListedGem> Listed(const gemtext::Words& words)
{
	// Each gem with what may tell it from another of the same name and condition: first what it does that they do not all
	// do (an effect, how long, a penalty), then, while two still read alike, its cost, then its number.
	struct Telling {
		ListedGem gem;
		std::vector<std::string> does;
		std::array<std::string, 2> more;
	};
	std::vector<Telling> tellings;
	for (int category = 0; category < gemtext::kCategories; ++category) {
		const std::string group = gemtext::CategoryName(category, words);
		for (const gems::GemRecord& gem : gems::All()) {
			if (gemtext::CategoryOf(gem) != category) continue;
			gemtext::GemSheet sheet = gemtext::SheetOf(gem, words);
			std::vector<std::string> does;
			for (gemtext::GemLine& effect : sheet.effects) does.push_back(std::move(effect.text));
			for (std::string* part : {&sheet.duration, &sheet.penalty})
				if (!part->empty()) does.push_back(std::move(*part));
			tellings.push_back({{gem.id, category, std::move(sheet.name), std::move(sheet.condition), group}, std::move(does),
				{std::move(sheet.slots), lines::kNumber + std::to_string(gem.number)}});
		}
	}
	const auto add = [](std::string& tells, const std::string& part) { tells += (tells.empty() ? "" : gemtext::kSeparator) + part; };
	std::map<std::pair<std::string, std::string>, std::vector<Telling*>> alike;
	for (Telling& t : tellings) alike[{t.gem.name, t.gem.tells}].push_back(&t);
	for (const auto& [read, group] : alike) {
		if (group.size() < 2) continue;
		for (Telling* t : group)
			for (const std::string& part : t->does)
				if (!std::ranges::all_of(group, [&](const Telling* other) { return std::ranges::find(other->does, part) != other->does.end(); }))
					add(t->gem.tells, part);
	}
	for (std::size_t part = 0; part < std::tuple_size_v<decltype(Telling::more)>; ++part) {
		std::map<std::pair<std::string, std::string>, int> seen;
		for (const Telling& t : tellings) ++seen[{t.gem.name, t.gem.tells}];
		for (Telling& t : tellings)
			if (seen[{t.gem.name, t.gem.tells}] > 1 && !t.more[part].empty()) add(t.gem.tells, t.more[part]);
	}
	std::vector<ListedGem> listed;
	listed.reserve(tellings.size());
	for (Telling& t : tellings) listed.push_back(std::move(t.gem));
	return listed;
}

std::vector<MenuEntry> ListRows(const Editing& editing, const GemSet& set, const std::vector<ListedGem>& listed, bool editable)
{
	std::vector<MenuEntry> rows{ShownValue(kEmptyCard, lines::kEmpty, std::string(),
		editable ? lines::kEmptyDetail : loc::T("selection.locked_detail"), editable, nullptr)};
	rows.reserve(listed.size() + 1);
	for (const ListedGem& gem : listed)
		if (!editing.category || gem.category == *editing.category) rows.push_back(GemCard(gem, editing, set, editable));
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
	editing = {fighter, set, 0, std::nullopt};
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
