// SFxT's gem editor pages (SfxtGemPages.hxx).
#include "ember/SfxtGemPages.hxx"

#include "common/Localization.hxx"
#include "ui/MenuRows.hxx"
#include "ui/RowId.hxx"

#include <algorithm>

namespace sfxte::gempages {

namespace {

namespace loc = sf4e::loc;

// Ember's words on the pages (the gems' own come from the game's files): English, as the product's overlay is for now.
namespace lines {
constexpr const char* kSetGroup = "Set";
constexpr const char* kGemsGroup = "Gems";
constexpr const char* kMoreGroup = "More";
constexpr const char* kSet = "Set";
constexpr const char* kSetDetail = "Left and Right choose which of your five sets to edit.";
constexpr const char* kName = "Name";
constexpr const char* kGem = "Gem ";
constexpr const char* kEmpty = "Empty";
constexpr const char* kEmptyDetail = "No gem in this place.";
constexpr const char* kChooseDetail = "Select chooses a gem for this place.";
constexpr const char* kFillFirst = "Fill the place before it first.";
constexpr const char* kCopy = "Copy sets from game save";
constexpr const char* kCopyDetail =
	"Copies the units you built in the game's Gem Customize into your empty sets, for every fighter. Never replaces a set you built.";
constexpr const char* kClear = "Clear this set";
constexpr const char* kClearDetail = "Empties this set and its name.";
constexpr const char* kCleared = " cleared.";
constexpr const char* kUnknownGem = "Not a gem this game has.";
constexpr const char* kTwiceAlready = "This set has it twice already.";
constexpr const char* kKindTwice = "This set has two of its kind already.";
constexpr const char* kThreeGems = "A set holds three gems.";
constexpr const char* kNotRead = "The game's save could not be read.";
constexpr const char* kNothingCopied = "Nothing to copy: your sets are already built, or the save has none.";
} // namespace lines

// The gems the set's places hold, counted from the first (a set is packed).
int Filled(const GemSet& set)
{
	int filled = 0;
	while (filled < kPlaces && GemAt(set, filled) != gems::kNoGem) ++filled;
	return filled;
}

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
	const bool reachable = place <= Filled(set);
	const std::string detail = !editable ? std::string(loc::T("selection.locked_detail")) :
		!reachable ? std::string(lines::kFillFirst) :
		sheet ? sheet->condition : std::string(lines::kChooseDetail);
	MenuEntry row = ShownValue(PlaceRowOf(place), lines::kGem + std::to_string(place + 1),
		sheet ? sheet->name : std::string(lines::kEmpty), detail, editable && reachable, lines::kGemsGroup);
	row.key = static_cast<std::uint64_t>(place);
	return row;
}

MenuEntry GemCard(const ListedGem& gem, const Editing& editing, const GemSet& set, bool editable)
{
	const std::optional<std::string> refusal = Refusal(set, editing.place, gem.id);
	const std::string& said = refusal ? *refusal : gem.condition;
	const std::string detail = editable ? said : std::string(loc::T("selection.locked_detail"));
	MenuEntry card = ShownValue(CardOf(gem.id), gem.name, said, detail, editable && !refusal, nullptr);
	card.group = gem.group;
	card.key = gem.id;
	card.quiet = refusal.has_value();
	return card;
}

Outcome AnswerSets(const MenuAction& action, MenuNavigation& nav, Editing& editing, const GemSet& set, bool editable)
{
	if (action.kind == MenuAction::Adjust && action.id == kSetRow) {
		editing.set = std::clamp(editing.set + action.delta, 0, gems::kOwnSets - 1);
		editing.place = 0;
		return {};
	}
	if (!editable) return {};
	if (action.kind == MenuAction::TextAccepted && action.id == kNameRow) {
		GemSet named = set;
		named.name = Trimmed(action.text);
		return {std::move(named)};
	}
	if (action.kind != MenuAction::Activate) return {};
	if (const std::optional<int> place = PlaceOfRow(action.id)) {
		editing.place = *place;
		nav.Push(kListPage);
		nav.Prefer(CardOf(GemAt(set, *place)));
		return {};
	}
	if (action.id == kCopyRow) return {std::nullopt, true};
	if (action.id == kClearRow) return {GemSet{}, false, savegems::OwnSetLabel(editing.set) + lines::kCleared};
	return {};
}

Outcome AnswerList(const MenuAction& action, MenuNavigation& nav, const Editing& editing, const GemSet& set, bool editable)
{
	if (!editable || action.kind != MenuAction::Activate) return {};
	const std::optional<std::uint16_t> id = action.id == kEmptyCard ? std::optional<std::uint16_t>(gems::kNoGem) : GemOfCard(action.id);
	if (!id) return {};
	if (const std::optional<std::string> refusal = Refusal(set, editing.place, *id)) return {std::nullopt, false, *refusal};
	nav.Return();
	nav.Prefer(PlaceRowOf(editing.place));
	return {WithGem(set, editing.place, *id)};
}

} // namespace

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

std::vector<MenuEntry> SetRows(const Editing& editing, const GemSet& set, const gemtext::Words& words, bool editable)
{
	std::vector<MenuEntry> rows;
	MenuEntry which = sf4e::ui::Value(kSetRow, lines::kSet, savegems::OwnSetLabel(editing.set), lines::kSetDetail);
	std::vector<std::string> labels;
	for (int n = 0; n < gems::kOwnSets; ++n) labels.push_back(savegems::OwnSetLabel(n));
	sf4e::ui::OfferSteps(which, labels);
	which.group = lines::kSetGroup;
	rows.push_back(std::move(which));
	MenuEntry name = sf4e::ui::TextRow(kNameRow, lines::kName, set.name, kGemSetNameBytes, editable);
	name.userText = true;
	name.group = lines::kSetGroup;
	rows.push_back(std::move(name));
	for (int place = 0; place < kPlaces; ++place) rows.push_back(PlaceRow(place, set, words, editable));
	MenuEntry copy = sf4e::ui::Row(kCopyRow, lines::kCopy, editable ? lines::kCopyDetail : loc::T("selection.locked_detail"), editable);
	copy.group = lines::kMoreGroup;
	rows.push_back(std::move(copy));
	const bool empty = set == GemSet{};
	MenuEntry clear = sf4e::ui::ConfirmRow(kClearRow, lines::kClear, lines::kClearDetail, editable && !empty);
	clear.group = lines::kMoreGroup;
	rows.push_back(std::move(clear));
	return rows;
}

std::vector<ListedGem> Listed(const gemtext::Words& words)
{
	std::vector<ListedGem> listed;
	for (int category = 0; category < gemtext::kCategories; ++category) {
		const std::string group = gemtext::CategoryName(category, words);
		for (const gems::GemRecord& gem : gems::All()) {
			if (gemtext::CategoryOf(gem) != category) continue;
			gemtext::GemSheet sheet = gemtext::SheetOf(gem, words);
			listed.push_back({gem.id, std::move(sheet.name), std::move(sheet.condition), group});
		}
	}
	return listed;
}

std::vector<MenuEntry> ListRows(const Editing& editing, const GemSet& set, const std::vector<ListedGem>& listed, bool editable)
{
	std::vector<MenuEntry> rows{ShownValue(kEmptyCard, lines::kEmpty, std::string(),
		editable ? lines::kEmptyDetail : loc::T("selection.locked_detail"), editable, nullptr)};
	rows.reserve(listed.size() + 1);
	for (const ListedGem& gem : listed) rows.push_back(GemCard(gem, editing, set, editable));
	return rows;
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

void Open(MenuNavigation& nav, Editing& editing, int fighter, gems::Choice choice)
{
	editing = {fighter, gems::OwnOf(choice).value_or(0), 0};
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

std::string CopiedLine(const savegems::Copied& copied)
{
	if (!copied.saveRead) return lines::kNotRead;
	if (copied.sets == 0) return lines::kNothingCopied;
	return "Copied " + std::to_string(copied.sets) + (copied.sets == 1 ? " set" : " sets") + " from the game's save.";
}

} // namespace sfxte::gempages
