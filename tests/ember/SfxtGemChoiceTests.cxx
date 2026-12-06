// SFxT's Gems page walked without a frame (src/ember/SfxtGemChoice): each fighter's cards under the table's rule, the set
// in use marked, Select equipping and going back (to the room or the team page), a refused card saying why, Y editing an
// own set or copying a fixed one, + New set, the editor's Back equipping what was built, the copy behind a confirmation,
// and the openings from the team page and the room bar. The game's words are stood in for by their keys.

#include "ember/SfxtGemChoice.hxx"
#include "ember/SfxtRoster.hxx"

#include <doctest/doctest.h>

#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

using namespace sfxte;
using gemchoice::Card;
using gemchoice::CardKind;
using pickpages::Slot;
using sf4e::ui::MenuAction;
using sf4e::ui::MenuEntry;
using sf4e::ui::MenuInput;
using sf4e::ui::MenuNavigation;

namespace {

int Id(const char* code)
{
	return roster::FighterIdOf(code);
}

const gemtext::Words& KeyWords()
{
	static const gemtext::Words words = [](std::string_view key) { return std::optional<std::string>(std::string(key)); };
	return words;
}

gems::Unit UnitOf(std::initializer_list<std::uint16_t> ids)
{
	gems::Unit unit = gems::kEmptyUnit;
	std::copy(ids.begin(), ids.end(), unit.begin());
	return unit;
}

// Ryu on point with one own set of his own (My set 2, "Rushdown"), Ken as his partner with none.
PlayerPick RyuAndKen()
{
	PlayerPick pick;
	pick.team.point = {Id("RYU"), 0, 0};
	pick.team.partner = {Id("KEN"), 0, 0};
	return pick;
}

gemchoice::TeamSets RyuOwnsOne()
{
	gemchoice::TeamSets own{};
	own[0][1] = {"Rushdown", UnitOf({1, 131})};
	return own;
}

MenuAction Act(MenuAction::Kind kind, std::string id = {}, int delta = 0)
{
	MenuAction action;
	action.kind = kind;
	action.id = std::move(id);
	action.delta = delta;
	return action;
}

MenuAction PressY()
{
	return Act(MenuAction::Shortcut, {}, MenuInput::Options);
}

const Card& CardOf(const std::vector<Card>& cards, Slot slot, gems::Choice choice)
{
	const Card* card = gemchoice::CardWithId(cards, gemchoice::CardIdOf(slot, choice));
	REQUIRE(card);
	return *card;
}

std::vector<Card> RowOf(const std::vector<Card>& cards, Slot slot)
{
	std::vector<Card> row;
	std::copy_if(cards.begin(), cards.end(), std::back_inserter(row), [slot](const Card& c) { return c.slot == slot; });
	return row;
}

// The Gems page as the team page opens it, on `slot`'s row.
MenuNavigation FromTeamPage(const PlayerPick& pick, Slot slot)
{
	MenuNavigation nav;
	nav.Push(pickpages::kTeam);
	gemchoice::Open(nav, slot, pick);
	return nav;
}

} // namespace

TEST_CASE("each fighter's row: No gems, the tournament sets, Capcom's where the fighter has them, own sets, then + New set")
{
	const PlayerPick pick = RyuAndKen();
	const std::vector<Card> cards = gemchoice::Cards(pick, RyuOwnsOne(), gems::Rule::Casual);
	const std::vector<Card> ryu = RowOf(cards, Slot::Point), ken = RowOf(cards, Slot::Partner);
	REQUIRE(ryu.size() + ken.size() == cards.size());
	CHECK(ryu.front().choice == gems::Choice::None);
	for (int n = 0; n < gems::kStandardSlots; ++n) CHECK(ryu[static_cast<std::size_t>(n + 1)].choice == gems::StandardChoice(n));
	CHECK(ryu[1].name == "Attack");
	const bool presets = gems::PresetUnit("RYU", 0).has_value();
	CHECK(static_cast<bool>(gemchoice::CardWithId(cards, gemchoice::CardIdOf(Slot::Point, gems::Choice::Preset1))) == presets);
	// Only the own set Ryu built shows, by its name; the new set is the first free one.
	CHECK(CardOf(cards, Slot::Point, gems::OwnChoice(1)).name == "My set 2 \xC2\xB7 Rushdown");
	CHECK_FALSE(gemchoice::CardWithId(cards, gemchoice::CardIdOf(Slot::Point, gems::OwnChoice(0))));
	CHECK(ryu.back().kind == CardKind::NewSet);
	CHECK(ryu.back().choice == gems::OwnChoice(0));
	CHECK(ryu.back().name == "+ New set");
	CHECK(ken.back().kind == CardKind::NewSet);
	CHECK(std::none_of(ken.begin(), ken.end(), [](const Card& c) { return c.kind == CardKind::Set && gems::OwnOf(c.choice); }));
	// Five sets built leave no + New set.
	gemchoice::TeamSets full{};
	for (GemSet& set : full[0]) set = {"", UnitOf({1})};
	CHECK(RowOf(gemchoice::Cards(pick, full, gems::Rule::Casual), Slot::Point).back().kind == CardKind::Set);
}

TEST_CASE("the table's rule: refused sets stay, dimmed with why; the set in use is the one the room takes")
{
	PlayerPick pick = RyuAndKen();
	pick.team.point.gems = gems::OwnChoice(1);
	std::vector<Card> cards = gemchoice::Cards(pick, RyuOwnsOne(), gems::Rule::Standard);
	const Card& own = CardOf(cards, Slot::Point, gems::OwnChoice(1));
	CHECK(own.refusal == std::optional<std::string>("Casual tables only: this table plays the tournament sets."));
	CHECK_FALSE(own.equipped);
	CHECK(CardOf(cards, Slot::Point, gems::Choice::None).equipped); // a Standard table plays the own set as No gems
	CHECK_FALSE(CardOf(cards, Slot::Point, gems::StandardChoice(3)).refusal);
	CHECK_FALSE(RowOf(cards, Slot::Point).back().refusal); // + New set builds whatever the table
	const std::vector<MenuEntry> entries = gemchoice::Entries(cards, KeyWords(), true);
	const auto entry = std::find_if(entries.begin(), entries.end(), [&](const MenuEntry& e) { return e.id == own.id; });
	REQUIRE(entry != entries.end());
	CHECK(entry->enabled); // Select on it says why rather than doing nothing
	CHECK(entry->detail == *own.refusal);

	cards = gemchoice::Cards(pick, RyuOwnsOne(), gems::Rule::Casual);
	CHECK(CardOf(cards, Slot::Point, gems::OwnChoice(1)).equipped);
	CHECK_FALSE(CardOf(cards, Slot::Point, gems::OwnChoice(1)).refusal);

	cards = gemchoice::Cards(pick, RyuOwnsOne(), gems::Rule::Off);
	CHECK(CardOf(cards, Slot::Point, gems::StandardChoice(0)).refusal == std::optional<std::string>("This table plays without gems."));
	CHECK_FALSE(CardOf(cards, Slot::Point, gems::Choice::None).refusal);

	// An own set with a name and no gems shows, and says it has none yet.
	gemchoice::TeamSets named{};
	named[0][2] = {"Later", gems::kEmptyUnit};
	CHECK(CardOf(gemchoice::Cards(pick, named, gems::Rule::Casual), Slot::Point, gems::OwnChoice(2)).refusal ==
		std::optional<std::string>("No gems in this set yet."));
}

TEST_CASE("the cards' neighbours: along a row, to the other row's set in use, and down to the copy behind a confirmation")
{
	PlayerPick pick = RyuAndKen();
	pick.team.partner.gems = gems::StandardChoice(2);
	const std::vector<Card> cards = gemchoice::Cards(pick, RyuOwnsOne(), gems::Rule::Casual);
	const std::vector<MenuEntry> entries = gemchoice::Entries(cards, KeyWords(), true);
	REQUIRE(entries.size() == cards.size() + 1);
	const MenuEntry& first = entries.front();
	CHECK(first.left == first.id);
	CHECK(first.right == cards[1].id);
	CHECK(first.up == first.id);
	CHECK(first.down == gemchoice::CardIdOf(Slot::Partner, gems::StandardChoice(2)));
	const std::size_t lastPoint = RowOf(cards, Slot::Point).size() - 1;
	CHECK(entries[lastPoint].right == entries[lastPoint].id);
	const MenuEntry& partner = entries[lastPoint + 1];
	CHECK(partner.up == gemchoice::CardIdOf(Slot::Point, gems::Choice::None));
	CHECK(partner.down == gemchoice::kCopyButton);
	const MenuEntry& copy = entries.back();
	CHECK(copy.id == gemchoice::kCopyButton);
	CHECK(copy.confirm);
	CHECK(copy.up == gemchoice::CardIdOf(Slot::Partner, gems::StandardChoice(2)));
	// What Y does, for the hint bar.
	CHECK(gemchoice::EditHint(cards.front()) == nullptr);
	CHECK(std::string(gemchoice::EditHint(CardOf(cards, Slot::Point, gems::OwnChoice(1)))) == "Edit");
	CHECK(std::string(gemchoice::EditHint(CardOf(cards, Slot::Point, gems::StandardChoice(0)))) == "Copy to my sets");
}

TEST_CASE("Select equips a set the table takes and goes back: to the team page, or to the room from the room bar")
{
	const PlayerPick pick = RyuAndKen();
	const gemchoice::TeamSets own = RyuOwnsOne();
	const std::vector<Card> cards = gemchoice::Cards(pick, own, gems::Rule::Standard);
	const gemchoice::Context context{pick, own, gems::Rule::Standard, true, cards};
	gemchoice::Session session;

	MenuNavigation nav = FromTeamPage(pick, Slot::Partner);
	CHECK(nav.Screen() == gemchoice::kPage);
	CHECK(nav.Focus() == gemchoice::CardIdOf(Slot::Partner, gems::Choice::None));
	const std::string pandora = gemchoice::CardIdOf(Slot::Partner, gems::StandardChoice(3));
	gemchoice::Outcome outcome = gemchoice::Answer(Act(MenuAction::Activate, pandora), gemchoice::kPage, nav, session, {}, context);
	REQUIRE(outcome.pick);
	CHECK(outcome.pick->team.partner.gems == gems::StandardChoice(3));
	CHECK(outcome.pick->team.point == pick.team.point);
	CHECK_FALSE(outcome.close);
	CHECK(nav.Screen() == pickpages::kTeam);
	CHECK(nav.Focus() == pickpages::kSlots[1].gems);

	// Opened from the room bar, a choice closes the picker, and so does Back.
	pickpages::PickerState fromRoom;
	pickpages::Open(sf4e::ui::SelectionStart::Options, pick, nav, fromRoom);
	CHECK(fromRoom.startPage == gemchoice::kPage);
	outcome = gemchoice::Answer(Act(MenuAction::Activate, pandora), gemchoice::kPage, nav, session, fromRoom, context);
	CHECK(outcome.pick);
	CHECK(outcome.close);
	CHECK(gemchoice::Answer(Act(MenuAction::Returned), gemchoice::kPage, nav, session, fromRoom, context).close);
	CHECK_FALSE(gemchoice::Answer(Act(MenuAction::Returned), gemchoice::kPage, nav, session, {}, context).close);

	// A set the rule refuses is not equipped: the line says why, and the page stays.
	nav = FromTeamPage(pick, Slot::Point);
	outcome = gemchoice::Answer(Act(MenuAction::Activate, gemchoice::CardIdOf(Slot::Point, gems::OwnChoice(1))), gemchoice::kPage, nav, session, {},
		context);
	CHECK_FALSE(outcome.pick);
	CHECK(outcome.notice == "Casual tables only: this table plays the tournament sets.");
	CHECK(nav.Screen() == gemchoice::kPage);

	// A locked pick looks and changes nothing.
	const gemchoice::Context locked{pick, own, gems::Rule::Standard, false, cards};
	CHECK_FALSE(gemchoice::Answer(Act(MenuAction::Activate, pandora), gemchoice::kPage, nav, session, {}, locked).pick);
	CHECK_FALSE(gemchoice::Answer(PressY(), gemchoice::kPage, nav, session, {}, locked).set);
	CHECK(nav.Screen() == gemchoice::kPage);
	const std::vector<MenuEntry> lockedEntries = gemchoice::Entries(cards, KeyWords(), false);
	CHECK(std::none_of(lockedEntries.begin(), lockedEntries.end(), [](const MenuEntry& e) { return e.enabled; }));
}

TEST_CASE("Y edits an own set, copies a fixed set into the first free one, and + New set starts one")
{
	const PlayerPick pick = RyuAndKen();
	const gemchoice::TeamSets own = RyuOwnsOne();
	const std::vector<Card> cards = gemchoice::Cards(pick, own, gems::Rule::Standard);
	const gemchoice::Context context{pick, own, gems::Rule::Standard, true, cards};
	gemchoice::Session session;

	// An own set: the editor on it.
	MenuNavigation nav = FromTeamPage(pick, Slot::Point);
	nav.Prefer(gemchoice::CardIdOf(Slot::Point, gems::OwnChoice(1)));
	gemchoice::Outcome outcome = gemchoice::Answer(PressY(), gemchoice::kPage, nav, session, {}, context);
	CHECK_FALSE(outcome.set);
	CHECK(nav.Screen() == gempages::kSetsPage);
	CHECK(session.slot == Slot::Point);
	CHECK(session.editing.fighter == Id("RYU"));
	CHECK(session.editing.set == 1);

	// A tournament set: copied, by its name, into My set 1 (the first free), which opens.
	nav = FromTeamPage(pick, Slot::Partner);
	nav.Prefer(gemchoice::CardIdOf(Slot::Partner, gems::StandardChoice(0)));
	outcome = gemchoice::Answer(PressY(), gemchoice::kPage, nav, session, {}, context);
	REQUIRE(outcome.set);
	CHECK(*outcome.set == GemSet{"Attack", gems::StandardSets()[0]});
	CHECK(session.slot == Slot::Partner);
	CHECK(session.editing.fighter == Id("KEN"));
	CHECK(session.editing.set == 0);
	CHECK(nav.Screen() == gempages::kSetsPage);

	// No gems: Y does nothing. Five sets built: nothing is copied, and the line says why.
	nav = FromTeamPage(pick, Slot::Point);
	CHECK_FALSE(gemchoice::Answer(PressY(), gemchoice::kPage, nav, session, {}, context).set);
	CHECK(nav.Screen() == gemchoice::kPage);
	gemchoice::TeamSets full{};
	for (GemSet& set : full[0]) set = {"", UnitOf({1})};
	const std::vector<Card> fullCards = gemchoice::Cards(pick, full, gems::Rule::Casual);
	nav.Prefer(gemchoice::CardIdOf(Slot::Point, gems::StandardChoice(1)));
	outcome = gemchoice::Answer(PressY(), gemchoice::kPage, nav, session, {}, {pick, full, gems::Rule::Casual, true, fullCards});
	CHECK_FALSE(outcome.set);
	CHECK_FALSE(outcome.notice.empty());
	CHECK(nav.Screen() == gemchoice::kPage);

	// + New set, by Select or Y: the editor on the first free set, nothing stored yet.
	const std::string newSet = RowOf(cards, Slot::Point).back().id;
	for (const MenuAction& action : {Act(MenuAction::Activate, newSet), PressY()}) {
		nav = FromTeamPage(pick, Slot::Point);
		nav.Prefer(newSet);
		outcome = gemchoice::Answer(action, gemchoice::kPage, nav, session, {}, context);
		CHECK_FALSE(outcome.set);
		CHECK_FALSE(outcome.pick);
		CHECK(nav.Screen() == gempages::kSetsPage);
		CHECK(session.editing.set == 0);
	}

	// The copy asks first (a confirmation row), then copies.
	CHECK(gemchoice::Answer(Act(MenuAction::Activate, gemchoice::kCopyButton), gemchoice::kPage, nav, session, {}, context).copyFromSave);
	CHECK(gemchoice::CopiedLine({3, true}) == "Copied 3 sets from the game's save.");
	CHECK(gemchoice::CopiedLine({1, true}) == "Copied 1 set from the game's save.");
	CHECK(gemchoice::CopiedLine({0, false}) == "The game's save could not be read.");
	CHECK_FALSE(gemchoice::CopiedLine({0, true}).empty());
}

TEST_CASE("Back from the editor equips the set built where the table takes it, and says which tables do where not")
{
	const PlayerPick pick = RyuAndKen();
	const gemchoice::TeamSets own = RyuOwnsOne();
	gemchoice::Session session{Slot::Point, {Id("RYU"), 1, 0, std::nullopt}};
	const MenuAction back = Act(MenuAction::Returned);

	MenuNavigation nav = FromTeamPage(pick, Slot::Point);
	std::vector<Card> cards = gemchoice::Cards(pick, own, gems::Rule::Casual);
	gemchoice::Outcome outcome = gemchoice::Answer(back, gempages::kSetsPage, nav, session, {}, {pick, own, gems::Rule::Casual, true, cards});
	REQUIRE(outcome.pick);
	CHECK(outcome.pick->team.point.gems == gems::OwnChoice(1));
	CHECK(outcome.notice == "Ryu carries My set 2 \xC2\xB7 Rushdown.");
	CHECK(nav.Focus() == gemchoice::CardIdOf(Slot::Point, gems::OwnChoice(1)));

	cards = gemchoice::Cards(pick, own, gems::Rule::Standard);
	outcome = gemchoice::Answer(back, gempages::kSetsPage, nav, session, {}, {pick, own, gems::Rule::Standard, true, cards});
	CHECK_FALSE(outcome.pick);
	CHECK(outcome.notice == "My set 2 \xC2\xB7 Rushdown saved. Only Casual tables play your own sets.");

	// A set cleared in the editor is carried by nobody.
	PlayerPick carrying = pick;
	carrying.team.point.gems = gems::OwnChoice(1);
	const gemchoice::TeamSets cleared{};
	cards = gemchoice::Cards(carrying, cleared, gems::Rule::Casual);
	outcome = gemchoice::Answer(back, gempages::kSetsPage, nav, session, {}, {carrying, cleared, gems::Rule::Casual, true, cards});
	REQUIRE(outcome.pick);
	CHECK(outcome.pick->team.point.gems == gems::Choice::None);

	// The editor's own pages answer through it: a gem chosen is the set to store.
	nav.Push(gempages::kSetsPage);
	nav.Push(gempages::kListPage);
	session.editing.place = 2;
	outcome = gemchoice::Answer(Act(MenuAction::Activate, gempages::CardOf(2)), gempages::kListPage, nav, session, {},
		{pick, own, gems::Rule::Casual, true, cards});
	REQUIRE(outcome.set);
	CHECK(outcome.set->unit == UnitOf({1, 131, 2}));
	CHECK(&gemchoice::EditedSet(session, own) == &own[0][1]);
}
