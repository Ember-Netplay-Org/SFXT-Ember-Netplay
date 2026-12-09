// SFxT's Gems page walked without a frame (src/ember/SfxtGemChoice): each fighter's cards under the table's rule, + New
// set and the own sets first, the set in use marked, a tab per fighter, Select equipping and going back (to the room or
// the team page), a refused card saying why, Y editing an own set or copying a fixed one, leaving the editor (Back or
// Done) equipping what was built, the copy behind a confirmation, and the openings from the team page and the room bar.
// The game's words are stood in for by their keys.

#include "ember/SfxtGemChoice.hxx"
#include "ember/SfxtRoster.hxx"

#include <doctest/doctest.h>

#include <algorithm>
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

// The Gems page as the team page opens it, on `slot`'s row.
MenuNavigation FromTeamPage(const PlayerPick& pick, Slot slot)
{
	MenuNavigation nav;
	nav.Push(pickpages::kTeam);
	gemchoice::Open(nav, slot, pick);
	return nav;
}

} // namespace

TEST_CASE("each fighter's cards: + New set, own sets, No gems, the tournament sets, then Capcom's where the fighter has them")
{
	const PlayerPick pick = RyuAndKen();
	const std::vector<Card> ryu = gemchoice::Cards(pick, RyuOwnsOne(), gems::Rule::Casual, Slot::Point);
	const std::vector<Card> ken = gemchoice::Cards(pick, RyuOwnsOne(), gems::Rule::Casual, Slot::Partner);
	REQUIRE(ryu.size() >= 8);
	// + New set first: the first free own set, whatever the table.
	CHECK(ryu[0].kind == CardKind::NewSet);
	CHECK(ryu[0].choice == gems::OwnChoice(0));
	CHECK(ryu[0].name == "New set");
	CHECK_FALSE(ryu[0].refusal);
	// Only the own set Ryu built shows, by its name, before the fixed sets.
	CHECK(ryu[1].choice == gems::OwnChoice(1));
	CHECK(ryu[1].name == "My set 2 \xC2\xB7 Rushdown");
	CHECK_FALSE(gemchoice::CardWithId(ryu, gemchoice::CardIdOf(Slot::Point, gems::OwnChoice(0))));
	CHECK(ryu[2].choice == gems::Choice::None);
	for (int n = 0; n < gems::kStandardSlots; ++n) CHECK(ryu[static_cast<std::size_t>(n + 3)].choice == gems::StandardChoice(n));
	CHECK(ryu[3].name == "Attack");
	const bool presets = gems::PresetUnit("RYU", 0).has_value();
	CHECK(static_cast<bool>(gemchoice::CardWithId(ryu, gemchoice::CardIdOf(Slot::Point, gems::Choice::Preset1))) == presets);
	CHECK(ryu.size() == (presets ? 10u : 8u));
	// Ken has no own set: + New set, then No gems.
	CHECK(ken[0].kind == CardKind::NewSet);
	CHECK(ken[1].choice == gems::Choice::None);
	CHECK(std::all_of(ken.begin(), ken.end(), [](const Card& c) { return c.slot == Slot::Partner && c.fighter == Id("KEN"); }));
	// Five sets built leave no + New set: the own sets lead.
	gemchoice::TeamSets full{};
	for (GemSet& set : full[0]) set = {"", UnitOf({1})};
	const std::vector<Card> built = gemchoice::Cards(pick, full, gems::Rule::Casual, Slot::Point);
	CHECK(std::none_of(built.begin(), built.end(), [](const Card& c) { return c.kind == CardKind::NewSet; }));
	CHECK(built[0].choice == gems::OwnChoice(0));
}

TEST_CASE("the table's rule: refused sets stay, dimmed with why; the set in use is the one the room takes")
{
	PlayerPick pick = RyuAndKen();
	pick.team.point.gems = gems::OwnChoice(1);
	std::vector<Card> cards = gemchoice::Cards(pick, RyuOwnsOne(), gems::Rule::Standard, Slot::Point);
	const Card& own = CardOf(cards, Slot::Point, gems::OwnChoice(1));
	CHECK(own.refusal == std::optional<std::string>("Casual tables only: this table plays the tournament sets."));
	CHECK_FALSE(own.equipped);
	CHECK(CardOf(cards, Slot::Point, gems::Choice::None).equipped); // a Standard table plays the own set as No gems
	CHECK_FALSE(CardOf(cards, Slot::Point, gems::StandardChoice(3)).refusal);
	CHECK_FALSE(cards.front().refusal); // + New set builds whatever the table
	const std::vector<MenuEntry> entries = gemchoice::Entries(cards, KeyWords(), true);
	const auto entry = std::find_if(entries.begin(), entries.end(), [&](const MenuEntry& e) { return e.id == own.id; });
	REQUIRE(entry != entries.end());
	CHECK(entry->enabled); // Select on it says why rather than doing nothing
	CHECK(entry->detail == *own.refusal);

	cards = gemchoice::Cards(pick, RyuOwnsOne(), gems::Rule::Casual, Slot::Point);
	CHECK(CardOf(cards, Slot::Point, gems::OwnChoice(1)).equipped);
	CHECK_FALSE(CardOf(cards, Slot::Point, gems::OwnChoice(1)).refusal);

	cards = gemchoice::Cards(pick, RyuOwnsOne(), gems::Rule::Off, Slot::Point);
	CHECK(CardOf(cards, Slot::Point, gems::StandardChoice(0)).refusal == std::optional<std::string>("This table plays without gems."));
	CHECK_FALSE(CardOf(cards, Slot::Point, gems::Choice::None).refusal);

	// An own set with a name and no gems shows, and says it has none yet.
	gemchoice::TeamSets named{};
	named[0][2] = {"Later", gems::kEmptyUnit};
	CHECK(CardOf(gemchoice::Cards(pick, named, gems::Rule::Casual, Slot::Point), Slot::Point, gems::OwnChoice(2)).refusal ==
		std::optional<std::string>("No gems in this set yet."));
}

TEST_CASE("at a table of pairs the page has the one fighter the player plays, and a partner's card is not followed")
{
	const PlayerPick pick = RyuAndKen();
	const auto tabs = gemchoice::FighterTabs(pick, pickpages::kOneFighter);
	REQUIRE(tabs.size() == 1);
	CHECK(tabs[0].second == "Your fighter \xC2\xB7 Ryu");
	gemchoice::Session session;
	gemchoice::Follow(session, gemchoice::CardIdOf(Slot::Partner, gems::Choice::None), pickpages::kOneFighter);
	CHECK(session.slot == Slot::Point);
}

TEST_CASE("a tab per fighter: the page shows the focused card's fighter, and a tab lands on its set in use")
{
	PlayerPick pick = RyuAndKen();
	pick.team.partner.gems = gems::StandardChoice(2);
	const gemchoice::TeamSets own = RyuOwnsOne();
	const auto tabs = gemchoice::FighterTabs(pick, pickpages::kSlots);
	REQUIRE(tabs.size() == 2);
	CHECK(tabs[0].second == "Point \xC2\xB7 Ryu");
	CHECK(tabs[1].second == "Partner \xC2\xB7 Ken");

	gemchoice::Session session;
	MenuNavigation nav = FromTeamPage(pick, Slot::Partner);
	gemchoice::Follow(session, nav.Focus(), pickpages::kSlots);
	CHECK(session.slot == Slot::Partner);
	CHECK(gemchoice::TabOf(session) == 1);
	gemchoice::Follow(session, gemchoice::kCopyButton, pickpages::kSlots); // the copy is no fighter's: the page stays
	CHECK(session.slot == Slot::Partner);

	const std::vector<Card> ken = gemchoice::Cards(pick, own, gems::Rule::Casual, Slot::Partner);
	const gemchoice::Context context{pick, own, gems::Rule::Casual, true, ken};
	gemchoice::Answer(Act(MenuAction::Shortcut, tabs[0].first), gemchoice::kPage, nav, session, {}, context);
	CHECK(session.slot == Slot::Point);
	CHECK(nav.Focus() == gemchoice::CardIdOf(Slot::Point, gems::Choice::None)); // Ryu's set in use
	gemchoice::Answer(Act(MenuAction::Shortcut, tabs[1].first), gemchoice::kPage, nav, session, {}, context);
	CHECK(nav.Focus() == gemchoice::CardIdOf(Slot::Partner, gems::StandardChoice(2)));

	// The entries: a card each, then the copy behind a confirmation.
	const std::vector<MenuEntry> entries = gemchoice::Entries(ken, KeyWords(), true);
	REQUIRE(entries.size() == ken.size() + 1);
	CHECK(entries.back().id == gemchoice::kCopyButton);
	CHECK(entries.back().confirm);
	CHECK(entries.front().hint == "Build");
	// What Y does, for the hint bar.
	CHECK(gemchoice::EditHint(CardOf(ken, Slot::Partner, gems::Choice::None)) == nullptr);
	const std::vector<Card> ryu = gemchoice::Cards(pick, own, gems::Rule::Casual, Slot::Point);
	CHECK(std::string(gemchoice::EditHint(CardOf(ryu, Slot::Point, gems::OwnChoice(1)))) == "Edit");
	CHECK(std::string(gemchoice::EditHint(CardOf(ryu, Slot::Point, gems::StandardChoice(0)))) == "Copy to my sets");
}

TEST_CASE("Select equips a set the table takes and goes back: to the team page, or to the room from the room bar")
{
	const PlayerPick pick = RyuAndKen();
	const gemchoice::TeamSets own = RyuOwnsOne();
	const std::vector<Card> cards = gemchoice::Cards(pick, own, gems::Rule::Standard, Slot::Partner);
	const gemchoice::Context context{pick, own, gems::Rule::Standard, true, cards};
	const std::vector<Card> ryu = gemchoice::Cards(pick, own, gems::Rule::Standard, Slot::Point);
	const gemchoice::Context onRyu{pick, own, gems::Rule::Standard, true, ryu};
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
		onRyu);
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
	const std::vector<Card> cards = gemchoice::Cards(pick, own, gems::Rule::Standard, Slot::Point);
	const gemchoice::Context context{pick, own, gems::Rule::Standard, true, cards};
	const std::vector<Card> ken = gemchoice::Cards(pick, own, gems::Rule::Standard, Slot::Partner);
	gemchoice::Session session;

	// An own set: the editor on it, nothing stored yet.
	MenuNavigation nav = FromTeamPage(pick, Slot::Point);
	nav.Prefer(gemchoice::CardIdOf(Slot::Point, gems::OwnChoice(1)));
	gemchoice::Outcome outcome = gemchoice::Answer(PressY(), gemchoice::kPage, nav, session, {}, context);
	CHECK_FALSE(outcome.set);
	CHECK(nav.Screen() == gempages::kSetsPage);
	CHECK(session.slot == Slot::Point);
	CHECK(session.editing.fighter == Id("RYU"));
	CHECK(session.editing.set == 1);
	CHECK(session.saved == gempages::SaveState::Untouched);

	// A tournament set: copied, by its name, into My set 1 (the first free), which opens.
	nav = FromTeamPage(pick, Slot::Partner);
	nav.Prefer(gemchoice::CardIdOf(Slot::Partner, gems::StandardChoice(0)));
	outcome = gemchoice::Answer(PressY(), gemchoice::kPage, nav, session, {}, {pick, own, gems::Rule::Standard, true, ken});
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
	const std::vector<Card> fullCards = gemchoice::Cards(pick, full, gems::Rule::Casual, Slot::Point);
	nav.Prefer(gemchoice::CardIdOf(Slot::Point, gems::StandardChoice(1)));
	outcome = gemchoice::Answer(PressY(), gemchoice::kPage, nav, session, {}, {pick, full, gems::Rule::Casual, true, fullCards});
	CHECK_FALSE(outcome.set);
	CHECK_FALSE(outcome.notice.empty());
	CHECK(nav.Screen() == gemchoice::kPage);

	// + New set, by Select or Y: the editor on the first free set, nothing stored yet.
	const std::string newSet = cards.front().id;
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

TEST_CASE("leaving the editor equips the set built where the table takes it, and says which tables do where not")
{
	const PlayerPick pick = RyuAndKen();
	const gemchoice::TeamSets own = RyuOwnsOne();
	gemchoice::Session session{Slot::Point, {Id("RYU"), 1, 0, std::nullopt, {}}};
	const MenuAction back = Act(MenuAction::Returned);

	MenuNavigation nav = FromTeamPage(pick, Slot::Point);
	std::vector<Card> cards = gemchoice::Cards(pick, own, gems::Rule::Casual, Slot::Point);
	gemchoice::Outcome outcome = gemchoice::Answer(back, gempages::kSetsPage, nav, session, {}, {pick, own, gems::Rule::Casual, true, cards});
	REQUIRE(outcome.pick);
	CHECK(outcome.pick->team.point.gems == gems::OwnChoice(1));
	CHECK(outcome.notice == "Ryu carries My set 2 \xC2\xB7 Rushdown.");
	CHECK(nav.Focus() == gemchoice::CardIdOf(Slot::Point, gems::OwnChoice(1)));

	cards = gemchoice::Cards(pick, own, gems::Rule::Standard, Slot::Point);
	outcome = gemchoice::Answer(back, gempages::kSetsPage, nav, session, {}, {pick, own, gems::Rule::Standard, true, cards});
	CHECK_FALSE(outcome.pick);
	CHECK(outcome.notice == "My set 2 \xC2\xB7 Rushdown saved. Only Casual tables play your own sets.");

	// A set cleared in the editor is carried by nobody.
	PlayerPick carrying = pick;
	carrying.team.point.gems = gems::OwnChoice(1);
	const gemchoice::TeamSets cleared{};
	cards = gemchoice::Cards(carrying, cleared, gems::Rule::Casual, Slot::Point);
	outcome = gemchoice::Answer(back, gempages::kSetsPage, nav, session, {}, {carrying, cleared, gems::Rule::Casual, true, cards});
	REQUIRE(outcome.pick);
	CHECK(outcome.pick->team.point.gems == gems::Choice::None);

	// Done on the set page leaves as Back does.
	nav.Push(gempages::kSetsPage);
	cards = gemchoice::Cards(pick, own, gems::Rule::Casual, Slot::Point);
	outcome = gemchoice::Answer(Act(MenuAction::Activate, gempages::kDoneRow), gempages::kSetsPage, nav, session, {},
		{pick, own, gems::Rule::Casual, true, cards});
	CHECK(nav.Screen() == gemchoice::kPage);
	REQUIRE(outcome.pick);
	CHECK(outcome.pick->team.point.gems == gems::OwnChoice(1));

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
