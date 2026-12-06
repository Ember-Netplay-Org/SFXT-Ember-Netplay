// SFxT's gem editor pages walked without a frame (src/ember/SfxtGemPages): a set kept packed, the game's rules as a row's
// refusal, the list in the game's categories and under their tabs, no two rows alike, the journey from a set to a gem and
// on to the next empty place, a set's name and clearing it. The game's words are stood in for by their keys.

#include "ember/SfxtGemPages.hxx"
#include "ember/SfxtRoster.hxx"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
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

TEST_CASE("the list is Empty, then every gem once, in the game's categories")
{
	const gempages::Editing editing{Ryu(), 0, 2};
	const GemSet set = SetOf({kAssistThree, kBoostA});
	const std::vector<MenuEntry> rows = gempages::ListRows(editing, set, gempages::Listed(KeyWords()), true);
	// No two rows read alike: where two gems share a name and a condition, the row says what tells them apart.
	std::set<std::pair<std::string, std::string>> read;
	for (const gempages::ListedGem& gem : gempages::Listed(KeyWords())) CHECK_MESSAGE(read.insert({gem.name, gem.tells}).second, gem.name);
	REQUIRE(rows.size() == gems::All().size() + 1);
	CHECK(rows.front().id == gempages::kEmptyCard);
	int category = 0;
	for (std::size_t n = 1; n < rows.size(); ++n) {
		const int now = gemtext::CategoryOf(*gems::Find(static_cast<std::uint16_t>(rows[n].key)));
		CHECK(now >= category);
		category = now;
	}
	const MenuEntry& refused = Entry(rows, gempages::CardOf(kAssistThreeOther));
	CHECK_FALSE(refused.enabled);
	CHECK(refused.detail == "Needs 3 slots; 1 free.");
	CHECK(Entry(rows, gempages::CardOf(kBoostB)).enabled);
	CHECK_FALSE(gempages::ListRows(editing, set, gempages::Listed(KeyWords()), false)[0].enabled); // a locked pick lists, changes nothing
}

TEST_CASE("a row adds only what tells a gem from its look-alikes, never what they all do")
{
	std::map<std::pair<std::string, std::string>, std::vector<const gems::GemRecord*>> alike;
	for (const gems::GemRecord& gem : gems::All()) {
		const gemtext::GemSheet sheet = gemtext::SheetOf(gem, KeyWords());
		alike[{sheet.name, sheet.condition}].push_back(&gem);
	}
	std::map<std::uint16_t, std::string> tells;
	for (const gempages::ListedGem& gem : gempages::Listed(KeyWords())) tells[gem.id] = gem.tells;
	const auto does = [](const gems::GemRecord& gem, const std::string& text) {
		return std::ranges::any_of(gemtext::SheetOf(gem, KeyWords()).effects, [&](const gemtext::GemLine& effect) { return effect.text == text; });
	};
	int shared = 0;
	for (const auto& [read, group] : alike) {
		if (group.size() < 2) continue;
		for (const gemtext::GemLine& effect : gemtext::SheetOf(*group.front(), KeyWords()).effects) {
			if (!std::ranges::all_of(group, [&](const gems::GemRecord* gem) { return does(*gem, effect.text); })) continue;
			++shared;
			for (const gems::GemRecord* gem : group)
				CHECK_MESSAGE(tells[gem->id].find(std::string(gemtext::kSeparator) + effect.text) == std::string::npos, tells[gem->id]);
		}
	}
	CHECK(shared > 0);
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
	std::vector<MenuEntry> rows = gempages::ListRows(editing, GemSet{}, listed, true);
	CHECK(rows.front().id == gempages::kEmptyCard);
	for (std::size_t n = 1; n < rows.size(); ++n) CHECK(gemtext::CategoryOf(*gems::Find(static_cast<std::uint16_t>(rows[n].key))) == boost);
	gempages::Answer(Act(MenuAction::Shortcut, tabs.back().first), nav.Screen(), nav, editing, GemSet{}, false);
	CHECK(editing.category == gemtext::kAssistCategory);
	CHECK(nav.Focus() == gempages::kEmptyCard);
	gempages::Answer(Act(MenuAction::Shortcut, gempages::kAllTab), nav.Screen(), nav, editing, GemSet{}, false);
	CHECK_FALSE(editing.category);
	CHECK(gempages::ListRows(editing, GemSet{}, listed, true).size() == listed.size() + 1);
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
	CHECK(rows.size() == static_cast<std::size_t>(gempages::kPlaces + 2)); // Name, the places, Clear: no set to step
}

TEST_CASE("from a set to a gem, and on to the next empty place")
{
	MenuNavigation nav("team");
	gempages::Editing editing;
	gempages::Open(nav, editing, Ryu(), 2);
	CHECK(editing == gempages::Editing{Ryu(), 2, 0});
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

TEST_CASE("a set's name and clearing")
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
}
