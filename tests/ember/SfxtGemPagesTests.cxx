// SFxT's gem editor pages walked without a frame (src/ember/SfxtGemPages): a set kept packed, the game's rules as a row's
// refusal, the list in the game's categories by name and under their tabs, no two rows alike, the search, the journey from
// a set to a gem and on to the next empty place, a set's name, Done, the saved line and clearing. The game's words are
// stood in for by their keys.

#include "ember/SfxtGemPages.hxx"
#include "ember/SfxtRoster.hxx"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <tuple>
#include <string>
#include <utility>
#include <vector>

using namespace sfxte;
using gempages::MenuAction;
using gempages::MenuEntry;
using gempages::MenuNavigation;

namespace {

// Ids from the game's table (src/ember/SfxtGemData.inc): boost gems of one slot, and an assist gem of three.
constexpr std::uint16_t kBoostA = 1;
constexpr std::uint16_t kBoostB = 2;
constexpr std::uint16_t kBoostC = 3;
constexpr std::uint16_t kAssistThree = 514;
constexpr std::uint16_t kAssistThreeOther = 518;

const gemtext::Words& KeyWords()
{
	static const gemtext::Words words = [](std::string_view key) { return std::optional<std::string>(std::string(key)); };
	return words;
}

GemSet SetOf(std::initializer_list<std::uint16_t> ids, std::string name = {})
{
	GemSet set{std::move(name), gems::kEmptyUnit};
	std::size_t at = 0;
	for (const std::uint16_t id : ids) set.unit[at++] = id;
	return set;
}

MenuAction Act(MenuAction::Kind kind, std::string id, int delta = 0, std::string text = {})
{
	MenuAction action;
	action.kind = kind;
	action.id = std::move(id);
	action.delta = delta;
	action.text = std::move(text);
	return action;
}

const MenuEntry& Entry(const std::vector<MenuEntry>& entries, const std::string& id)
{
	const auto found = std::find_if(entries.begin(), entries.end(), [&](const MenuEntry& e) { return e.id == id; });
	REQUIRE(found != entries.end());
	return *found;
}

int Ryu()
{
	return roster::FighterIdOf("RYU");
}

} // namespace

TEST_CASE("a set stays packed: emptying a place moves the gems after it up")
{
	const GemSet set = SetOf({kBoostA, kBoostB, kBoostC});
	CHECK(gempages::WithGem(set, 0, gems::kNoGem).unit == SetOf({kBoostB, kBoostC}).unit);
	CHECK(gempages::WithGem(SetOf({}), 2, kBoostA).unit == SetOf({kBoostA}).unit);
	CHECK(gempages::WithGem(set, gempages::kPlaces, kBoostA) == set); // past the places: unchanged
	CHECK(gempages::GemAt(set, 1) == kBoostB);
	CHECK(gempages::GemAt(set, -1) == gems::kNoGem);
}

TEST_CASE("the game's rules refuse a gem with why")
{
	const GemSet set = SetOf({kAssistThree, kBoostA});
	CHECK(gempages::Refusal(set, 2, kAssistThreeOther) == std::optional<std::string>("Needs 3 slots; 1 free."));
	CHECK_FALSE(gempages::Refusal(set, 0, kAssistThreeOther)); // in place of the other three-slot gem it fits
	CHECK(gempages::Refusal(SetOf({kBoostA, kBoostA}), 2, kBoostA) == std::optional<std::string>("This set has it twice already."));
	CHECK_FALSE(gempages::Refusal(SetOf({kBoostA, kBoostA}), 1, kBoostA)); // replacing one keeps two
	CHECK_FALSE(gempages::Refusal(set, 1, gems::kNoGem));                   // Empty always goes
}

TEST_CASE("rows and cards name places and gems, and nothing else")
{
	CHECK(gempages::PlaceOfRow(gempages::PlaceRowOf(2)) == 2);
	CHECK_FALSE(gempages::PlaceOfRow(gempages::PlaceRowOf(gempages::kPlaces)));
	CHECK_FALSE(gempages::PlaceOfRow(gempages::kNameRow));
	CHECK(gempages::GemOfCard(gempages::CardOf(kBoostB)) == kBoostB);
	CHECK(gempages::CardOf(gems::kNoGem) == gempages::kEmptyCard);
	CHECK_FALSE(gempages::GemOfCard(gempages::kEmptyCard));
	CHECK_FALSE(gempages::GemOfCard(gempages::PlaceRowOf(0)));
	CHECK_FALSE(gempages::GemOfCard("gem-60000")); // no such gem
}

TEST_CASE("the list is Search, Empty, then every gem the Gem Customize offers once, in the game's categories by name")
{
	const gempages::Editing editing{Ryu(), 0, 2};
	const GemSet set = SetOf({kAssistThree, kBoostA});
	const std::vector<gempages::ListedGem> listed = gempages::Listed(KeyWords());
	const std::vector<MenuEntry> rows = gempages::ListRows(editing, set, listed, "", true);
	const auto offered = std::ranges::count_if(gems::All(), [](const gems::GemRecord& gem) { return gems::InGemMenu(gem); });
	REQUIRE(rows.size() == static_cast<std::size_t>(offered) + 2);
	CHECK_FALSE(gempages::ListedOf(listed, 327)); // Challenge mode's "Gem 327"
	CHECK(rows[0].id == gempages::kSearchRow);
	CHECK(rows[0].text);
	CHECK(rows[1].id == gempages::kEmptyCard);
	for (std::size_t n = 3; n < rows.size(); ++n) {
		const gempages::ListedGem& before = *gempages::ListedOf(listed, static_cast<std::uint16_t>(rows[n - 1].key));
		const gempages::ListedGem& now = *gempages::ListedOf(listed, static_cast<std::uint16_t>(rows[n].key));
		CHECK(std::tie(before.category, before.name) <= std::tie(now.category, now.name));
	}
	const MenuEntry& refused = Entry(rows, gempages::CardOf(kAssistThreeOther));
	CHECK_FALSE(refused.enabled);
	CHECK(refused.detail == "Needs 3 slots; 1 free.");
	CHECK(Entry(rows, gempages::CardOf(kBoostB)).enabled);
	CHECK_FALSE(gempages::ListRows(editing, set, listed, "", false)[1].enabled); // a locked pick lists, changes nothing
}

TEST_CASE("a row says what the gem does and what sets it off; rows that would still read alike add the cost, then the number")
{
	std::set<std::tuple<std::string, std::string, std::string>> read;
	for (const gempages::ListedGem& gem : gempages::Listed(KeyWords())) {
		CHECK_MESSAGE(read.insert({gem.name, gem.effect, gem.condition}).second, gem.name);
		const gemtext::GemSheet sheet = gemtext::SheetOf(*gems::Find(gem.id), KeyWords());
		CHECK(gem.condition == sheet.condition);
		const std::string does = sheet.effects.empty() ? sheet.duration : sheet.effects.front().text;
		CHECK(gem.effect.starts_with(does));
	}
}

TEST_CASE("the search: every word in a gem's name, effect or condition, in any case, with the tab; live while typed")
{
	const std::vector<gempages::ListedGem> listed = gempages::Listed(KeyWords());
	const gempages::ListedGem& boost = *gempages::ListedOf(listed, kBoostA);
	const gemtext::GemSheet sheet = gemtext::SheetOf(*gems::Find(kBoostA), KeyWords());
	CHECK(gempages::Matches(boost, ""));
	CHECK(gempages::Matches(boost, sheet.name));
	CHECK(gempages::Matches(boost, "  id_gmc_nam_0022  ")); // the name's key, lower case, spaces around
	CHECK(gempages::Matches(boost, sheet.condition + " " + sheet.effects.front().text));
	CHECK_FALSE(gempages::Matches(boost, sheet.name + " nothing-like-it"));

	gempages::Editing editing{Ryu(), 0, 0};
	editing.search = sheet.name;
	std::vector<MenuEntry> rows = gempages::ListRows(editing, GemSet{}, listed, editing.search, true);
	CHECK(rows.size() > 2);
	CHECK(rows[0].value == sheet.name); // the search row shows what it holds
	for (std::size_t n = 2; n < rows.size(); ++n) CHECK(rows[n].label == sheet.name);
	editing.category = gemtext::kAssistCategory; // a boost's name under Assist finds nothing
	CHECK(gempages::ListRows(editing, GemSet{}, listed, editing.search, true).size() == 2);

	// The list follows the draft while the search is open, the accepted search after.
	MenuNavigation nav("team");
	gempages::Open(nav, editing, Ryu(), 0);
	CHECK(editing.search.empty()); // the editor opens with none
	gempages::Answer(Act(MenuAction::Activate, gempages::PlaceRowOf(0)), nav.Screen(), nav, editing, GemSet{}, true);
	rows = gempages::ListRows(editing, GemSet{}, listed, gempages::Query(editing, nav), true);
	nav.Focus(gempages::kSearchRow, rows);
	nav.Choose(rows);
	nav.Draft("Fortitude");
	CHECK(gempages::Query(editing, nav) == "Fortitude");
	nav.Cancel();
	CHECK(gempages::Query(editing, nav).empty());
	gempages::Answer(Act(MenuAction::TextAccepted, gempages::kSearchRow, 0, "  rush  "), nav.Screen(), nav, editing, GemSet{}, true);
	CHECK(editing.search == "rush");
	CHECK(gempages::Query(editing, nav) == "rush");
	// Y opens the search; choosing a place again starts with none.
	CHECK(gempages::Answer(Act(MenuAction::Shortcut, {}, sf4e::ui::MenuInput::Options), nav.Screen(), nav, editing, GemSet{}, true).search);
	nav.Return();
	gempages::Answer(Act(MenuAction::Activate, gempages::PlaceRowOf(0)), nav.Screen(), nav, editing, GemSet{}, true);
	CHECK(editing.search.empty());
}

TEST_CASE("the list's tabs: All, then each category; a tab lists its own gems and keeps the focus where it can")
{
	const std::vector<gempages::ListedGem> listed = gempages::Listed(KeyWords());
	const auto tabs = gempages::ListTabs(KeyWords());
	REQUIRE(tabs.size() == static_cast<std::size_t>(gemtext::kCategories + 1));
	CHECK(tabs.front() == std::pair<std::string, std::string>(gempages::kAllTab, "All"));
	MenuNavigation nav("team");
	gempages::Editing editing;
	gempages::Open(nav, editing, Ryu(), 0);
	nav.Push(gempages::kListPage);
	nav.Prefer(gempages::CardOf(kBoostA));
	const int boost = gemtext::CategoryOf(*gems::Find(kBoostA));
	// The boost's own tab keeps it focused; the Assist tab has no place for it, so Empty takes the focus.
	gempages::Answer(Act(MenuAction::Shortcut, tabs[static_cast<std::size_t>(boost + 1)].first), nav.Screen(), nav, editing, GemSet{}, false);
	CHECK(editing.category == boost);
	CHECK(gempages::TabOf(editing) == boost + 1);
	CHECK(nav.Focus() == gempages::CardOf(kBoostA));
	std::vector<MenuEntry> rows = gempages::ListRows(editing, GemSet{}, listed, "", true);
	CHECK(rows[1].id == gempages::kEmptyCard);
	for (std::size_t n = 2; n < rows.size(); ++n) CHECK(gemtext::CategoryOf(*gems::Find(static_cast<std::uint16_t>(rows[n].key))) == boost);
	gempages::Answer(Act(MenuAction::Shortcut, tabs.back().first), nav.Screen(), nav, editing, GemSet{}, false);
	CHECK(editing.category == gemtext::kAssistCategory);
	CHECK(nav.Focus() == gempages::kEmptyCard);
	gempages::Answer(Act(MenuAction::Shortcut, gempages::kAllTab), nav.Screen(), nav, editing, GemSet{}, false);
	CHECK_FALSE(editing.category);
	CHECK(gempages::ListRows(editing, GemSet{}, listed, "", true).size() == listed.size() + 2);
	// Opening the list for a place starts on All.
	editing.category = boost;
	nav.Return();
	gempages::Answer(Act(MenuAction::Activate, gempages::PlaceRowOf(0)), nav.Screen(), nav, editing, GemSet{}, true);
	CHECK_FALSE(editing.category);
}

TEST_CASE("a place past the first empty one waits for it; a filled one says emptying it moves the rest up")
{
	const std::vector<MenuEntry> rows = gempages::SetRows(SetOf({kBoostA, kBoostB}), KeyWords(), true);
	CHECK(Entry(rows, gempages::PlaceRowOf(0)).enabled);
	CHECK(Entry(rows, gempages::PlaceRowOf(2)).enabled);
	CHECK(Entry(rows, gempages::PlaceRowOf(0)).detail.find("moves the gems after it up") != std::string::npos);
	CHECK(Entry(rows, gempages::PlaceRowOf(1)).detail.find("moves the gems after it up") == std::string::npos); // the last
	CHECK_FALSE(Entry(gempages::SetRows(SetOf({kBoostA}), KeyWords(), true), gempages::PlaceRowOf(2)).enabled);
	CHECK(Entry(rows, gempages::kClearRow).enabled); // a set with a gem can be cleared
	CHECK_FALSE(Entry(gempages::SetRows(GemSet{}, KeyWords(), true), gempages::kClearRow).enabled);
	CHECK(rows.size() == static_cast<std::size_t>(gempages::kPlaces + 3)); // Name, the places, Done, Clear: no set to step
	CHECK(Entry(rows, gempages::kDoneRow).enabled);
}

TEST_CASE("from a set to a gem, and on to the next empty place")
{
	MenuNavigation nav("team");
	gempages::Editing editing;
	gempages::Open(nav, editing, Ryu(), 2);
	CHECK(editing == gempages::Editing{Ryu(), 2, 0, std::nullopt, {}});
	CHECK(nav.Screen() == gempages::kSetsPage);
	CHECK(nav.Focus() == gempages::PlaceRowOf(0));

	GemSet set = SetOf({kBoostA});
	gempages::Outcome outcome = gempages::Answer(Act(MenuAction::Activate, gempages::PlaceRowOf(1)), nav.Screen(), nav, editing, set, true);
	CHECK_FALSE(outcome.store);
	CHECK(editing.place == 1);
	CHECK(nav.Screen() == gempages::kListPage);
	CHECK(nav.Focus() == gempages::kEmptyCard);

	outcome = gempages::Answer(Act(MenuAction::Activate, gempages::CardOf(kAssistThree)), nav.Screen(), nav, editing, set, true);
	REQUIRE(outcome.store);
	CHECK(outcome.store->unit == SetOf({kBoostA, kAssistThree}).unit);
	CHECK(nav.Screen() == gempages::kSetsPage);
	CHECK(nav.Focus() == gempages::PlaceRowOf(2)); // the next empty place
	set = *outcome.store;

	// Emptying a place stays on it; a full set stays on the place filled.
	nav.Push(gempages::kListPage);
	editing.place = 0;
	outcome = gempages::Answer(Act(MenuAction::Activate, gempages::kEmptyCard), nav.Screen(), nav, editing, set, true);
	REQUIRE(outcome.store);
	CHECK(outcome.store->unit == SetOf({kAssistThree}).unit);
	CHECK(nav.Focus() == gempages::PlaceRowOf(0));
	nav.Push(gempages::kListPage);
	editing.place = 1;
	outcome = gempages::Answer(Act(MenuAction::Activate, gempages::CardOf(kBoostC)), nav.Screen(), nav, editing, SetOf({kBoostA, kBoostB, kBoostC}),
		true);
	REQUIRE(outcome.store);
	CHECK(nav.Focus() == gempages::PlaceRowOf(1));

	// A gem the set has no room for stays out, and the list stays open with why.
	nav.Push(gempages::kListPage);
	editing.place = 2;
	outcome = gempages::Answer(Act(MenuAction::Activate, gempages::CardOf(kAssistThreeOther)), nav.Screen(), nav, editing, set, true);
	CHECK_FALSE(outcome.store);
	CHECK(outcome.notice == "Needs 3 slots; 1 free.");
	CHECK(nav.Screen() == gempages::kListPage);
}

TEST_CASE("a locked pick still looks, never changes")
{
	MenuNavigation nav("team");
	gempages::Editing editing;
	gempages::Open(nav, editing, Ryu(), 0);
	CHECK_FALSE(gempages::Answer(Act(MenuAction::Activate, gempages::kClearRow), nav.Screen(), nav, editing, SetOf({kBoostA}), false).store);
	CHECK_FALSE(gempages::Answer(Act(MenuAction::TextAccepted, gempages::kNameRow, 0, "x"), nav.Screen(), nav, editing, GemSet{}, false).store);
	gempages::Answer(Act(MenuAction::Activate, gempages::PlaceRowOf(0)), nav.Screen(), nav, editing, GemSet{}, false);
	CHECK(nav.Screen() == gempages::kSetsPage);
}

TEST_CASE("a set's name, the saved line, Done and clearing")
{
	MenuNavigation nav("team");
	gempages::Editing editing;
	gempages::Open(nav, editing, Ryu(), 1);
	const GemSet set = SetOf({kBoostA}, "Old");

	gempages::Outcome outcome = gempages::Answer(Act(MenuAction::TextAccepted, gempages::kNameRow, 0, "  Rushdown  "), nav.Screen(), nav,
		editing, set, true);
	REQUIRE(outcome.store);
	CHECK(outcome.store->name == "Rushdown");
	CHECK(outcome.store->unit == set.unit);

	outcome = gempages::Answer(Act(MenuAction::Activate, gempages::kClearRow), nav.Screen(), nav, editing, set, true);
	REQUIRE(outcome.store);
	CHECK(*outcome.store == GemSet{});
	CHECK(outcome.notice == "My set 2 cleared.");

	// The line after a store names the set; Back and Done leave the editor, nothing else does.
	CHECK(gempages::SavedLine(1, SetOf({kBoostA}, "Rushdown")) == "Saved to My set 2 \xC2\xB7 Rushdown.");
	CHECK(gempages::SavedLine(0, SetOf({kBoostA})) == "Saved to My set 1.");
	CHECK(gempages::Leaves(Act(MenuAction::Returned, {})));
	CHECK(gempages::Leaves(Act(MenuAction::Activate, gempages::kDoneRow)));
	CHECK_FALSE(gempages::Leaves(Act(MenuAction::Activate, gempages::kClearRow)));
}
