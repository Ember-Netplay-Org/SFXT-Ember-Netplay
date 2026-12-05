// SFxT's gem editor pages walked without a frame (src/ember/SfxtGemPages): a set kept packed, the game's rules as a row's
// refusal, the list in the game's categories, the journey from a fighter's sets to a gem and back, a set's name, and the
// line a copy from the game's save leaves. The game's words are stood in for by their keys.

#include "ember/SfxtGemPages.hxx"
#include "ember/SfxtRoster.hxx"

#include <doctest/doctest.h>

#include <algorithm>
#include <string>

using namespace sfxte;
using gempages::MenuAction;
using gempages::MenuEntry;
using gempages::MenuNavigation;

namespace {

// Ids from the game's table (data/gems.json): boost gems of one slot, and an assist gem of three.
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

TEST_CASE("a place past the first empty one waits for it")
{
	const std::vector<MenuEntry> rows = gempages::SetRows({Ryu(), 0, 0}, SetOf({kBoostA}), KeyWords(), true);
	CHECK(Entry(rows, gempages::PlaceRowOf(0)).enabled);
	CHECK(Entry(rows, gempages::PlaceRowOf(1)).enabled);
	CHECK_FALSE(Entry(rows, gempages::PlaceRowOf(2)).enabled);
	CHECK(Entry(rows, gempages::kClearRow).enabled); // a set with a gem can be cleared
	CHECK_FALSE(Entry(gempages::SetRows({Ryu(), 0, 0}, GemSet{}, KeyWords(), true), gempages::kClearRow).enabled);
}

TEST_CASE("from a fighter's sets to a gem and back")
{
	MenuNavigation nav("team");
	gempages::Editing editing;
	gempages::Open(nav, editing, Ryu(), gems::OwnChoice(2));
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
	CHECK(nav.Focus() == gempages::PlaceRowOf(1));
	set = *outcome.store;

	// A gem the set has no room for stays out, and the list stays open with why.
	nav.Push(gempages::kListPage);
	editing.place = 2;
	outcome = gempages::Answer(Act(MenuAction::Activate, gempages::CardOf(kAssistThreeOther)), nav.Screen(), nav, editing, set, true);
	CHECK_FALSE(outcome.store);
	CHECK(outcome.notice == "Needs 3 slots; 1 free.");
	CHECK(nav.Screen() == gempages::kListPage);
}

TEST_CASE("Left and Right choose the set; a locked pick still looks, never changes")
{
	MenuNavigation nav("team");
	gempages::Editing editing;
	gempages::Open(nav, editing, Ryu(), gems::Choice::None);
	CHECK(editing.set == 0);
	gempages::Answer(Act(MenuAction::Adjust, gempages::kSetRow, -1), nav.Screen(), nav, editing, GemSet{}, false);
	CHECK(editing.set == 0); // held at the first
	gempages::Answer(Act(MenuAction::Adjust, gempages::kSetRow, 9), nav.Screen(), nav, editing, GemSet{}, false);
	CHECK(editing.set == gems::kOwnSets - 1);
	const gempages::Outcome locked = gempages::Answer(Act(MenuAction::Activate, gempages::kClearRow), nav.Screen(), nav, editing,
		SetOf({kBoostA}), false);
	CHECK_FALSE(locked.store);
	CHECK_FALSE(gempages::Answer(Act(MenuAction::Activate, gempages::kCopyRow), nav.Screen(), nav, editing, GemSet{}, false).copyFromSave);
}

TEST_CASE("a set's name, clearing and copying")
{
	MenuNavigation nav("team");
	gempages::Editing editing;
	gempages::Open(nav, editing, Ryu(), gems::OwnChoice(1));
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

	CHECK(gempages::Answer(Act(MenuAction::Activate, gempages::kCopyRow), nav.Screen(), nav, editing, set, true).copyFromSave);
	CHECK(gempages::CopiedLine({3, true}) == "Copied 3 sets from the game's save.");
	CHECK(gempages::CopiedLine({1, true}) == "Copied 1 set from the game's save.");
	CHECK(gempages::CopiedLine({0, false}) == "The game's save could not be read.");
	CHECK_FALSE(gempages::CopiedLine({0, true}).empty());
}
