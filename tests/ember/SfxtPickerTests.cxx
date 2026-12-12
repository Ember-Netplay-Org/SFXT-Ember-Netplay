// SFxT's picker walked without a frame (src/ember/SfxtPickPages, SfxtPickStore): the board on the game's own layout
// shape with its gaps and Random, moved over by the pad as the board places its tiles at 1280x720; which slot the board
// fills, the swap rule and Random; the team page's rows, the Floor row only where a stage has floors; the stage page's
// order and who chooses; every roster fighter in both slots through the codec; the openings; and the pick file.
#include <doctest/doctest.h>

#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtGemChoice.hxx"
#include "ember/SfxtPickPages.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtLook.hxx"
#include "ember/SfxtRoster.hxx"
#include "ember/SfxtSelectLayout.hxx"

#include "common/GameCatalog.hxx"
#include "common/Localization.hxx"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <span>
#include <string>
#include <variant>
#include <vector>

using namespace sfxte;
using namespace sfxte::pickpages;
using sf4e::ui::MenuInput;
using sf4e::ui::MenuRect;
using sf4e::ui::SelectionStart;

namespace {

int Id(const char* code)
{
	return roster::FighterIdOf(code);
}

std::string Card(const char* code)
{
	return CardOf(Id(code));
}

// Each slot's Gems row as a Casual table offers it to a fighter with Capcom's presets and no sets of their own.
const GemRow kGemRow{{{gems::Choice::None, "No gems"}, {gems::Choice::Preset1, "Capcom set 1"}, {gems::Choice::Preset2, "Capcom set 2"}},
	"Any set, your own too."};
const GemRows kGemRows{kGemRow, kGemRow};

// The game's select board as its layout file has it (chara_select/selector_layout.emz: blank cells round an 8 by 8
// box, its corners empty, Random left of Guile), every code a roster fighter.
constexpr char kFighterLayout[] =
	"#BL,#BL,#BL,#BL,#BL,#BL,#BL,#BL,#BL,#BL\r\n"
	"#BL,#BL,#BL,WHC,GKI,PCM,LRS,ALS,#BL,#BL\r\n"
	"#BL,#BL,#RN,GUL,ABL,HEI,KUM,LEI,CHR,#BL\r\n"
	"#BL,CNL,CMY,RYU,KEN,KAZ,NIN,BRY,JAC,#BL\r\n"
	"#BL,ZGF,RFS,DSM,SGT,JIN,XIA,YOS,RAV,#BL\r\n"
	"#BL,BSN,BLR,VEG,JRI,ASK,LIL,HWO,STE,#BL\r\n"
	"#BL,SKR,BLK,RLN,IBK,PAU,LAW,JUL,BOB,#BL\r\n"
	"#BL,GUY,CDY,PSN,HUG,KIN,MAR,CMG,#BL,#BL\r\n"
	"#BL,#BL,ELN,DDL,MGM,OGR,BLC,#BL,#BL,#BL\r\n";
// The stage-select board's shape (stage_select/selector_layout.emz).
constexpr char kStageLayout[] = "RND,JUR,DET\r\nUWZ,HFP,MSR\r\nMAD,BFU,ELV\r\nANT,PDB,TRN\r\n";

art::Board BoardOf(const char* text, int count, const char* (*codeAt)(int), std::string_view random)
{
	const auto layout = art::ParseSelectLayout(std::span(reinterpret_cast<const std::uint8_t*>(text), std::strlen(text)));
	REQUIRE(std::holds_alternative<art::SelectLayout>(layout));
	return art::PlaceOnBoard(std::get<art::SelectLayout>(layout), count,
		[&](std::string_view token) {
			for (int id = 0; id < count; ++id)
				if (token == codeAt(id)) return id;
			return -1;
		},
		random);
}

art::Board GameBoard()
{
	return WithRandom(BoardOf(kFighterLayout, roster::FighterCount(), [](int id) { return roster::FighterAt(id)->code; },
		art::kRandomFighterToken));
}

PlayerPick Team(const char* point, const char* partner)
{
	PlayerPick pick;
	pick.team.point.id = Id(point);
	pick.team.partner.id = Id(partner);
	return pick;
}

sf4e::ui::MenuAction Activate(const std::string& id)
{
	sf4e::ui::MenuAction action;
	action.kind = sf4e::ui::MenuAction::Activate;
	action.id = id;
	return action;
}

sf4e::ui::MenuAction Adjust(const char* id, int delta)
{
	sf4e::ui::MenuAction action;
	action.kind = sf4e::ui::MenuAction::Adjust;
	action.id = id;
	action.delta = delta;
	return action;
}

const sf4e::ui::MenuEntry* EntryOf(const std::vector<sf4e::ui::MenuEntry>& entries, const std::string& id)
{
	const auto found = std::find_if(entries.begin(), entries.end(), [&](const sf4e::ui::MenuEntry& e) { return e.id == id; });
	return found == entries.end() ? nullptr : &*found;
}

// The board's pane under its heading at 1280x720 (the body is 24-1256 by 90-650, the pane 380 wide 24 from the board,
// its heading 30 tall).
constexpr MenuRect kPane{876, 120, 1256, 650};

// The board's page at 1280x720 as DrawBoard places it (the tiles by FitBoard, the pane by LayOutPane), driven by a pad: each frame places every entry, then hands the navigation the buttons held.
class BoardWalk {
public:
	explicit BoardWalk(const PlayerPick& pick) : board_(GameBoard()), geometry_(FitBoard(board_, 24, 90, 828, 560, 6))
	{
		entries_ = BoardEntries(board_, pick, Slot::Point, {});
		std::ranges::move(PaneEntries(pick, {}, kGemRows), std::back_inserter(entries_));
		nav.Prefer(CardOf(pick, Slot::Point));
		Frame(0);
	}
	const BoardGeometry& Geometry() const { return geometry_; }
	// One press of `button` and its release.
	void Press(unsigned button)
	{
		Frame(button);
		Frame(0);
	}
	sf4e::ui::MenuNavigation nav;

private:
	void Frame(unsigned held)
	{
		for (const art::BoardCell& cell : board_.cells) nav.Place(CardOf(cell.id), geometry_.Tile(cell), {});
		const PaneLayout pane = LayOutPane(kPane, kSlots, 1);
		for (const SlotBlock& block : pane.slots) {
			nav.Place(block.slot.card, block.head, {});
			nav.Place(block.slot.costume, block.costume, {});
			nav.Place(block.slot.colour, block.colour, {});
			nav.Place(block.slot.gems, block.gems, {});
		}
		nav.Place(kStage, pane.stage, {});
		nav.Place(kTeamButton, pane.button, {});
		time_ += 1.0 / 60;
		nav.Update({held, time_}, entries_);
	}
	art::Board board_;
	BoardGeometry geometry_;
	std::vector<sf4e::ui::MenuEntry> entries_;
	double time_ = 0;
};

} // namespace

TEST_CASE("the board is the game's layout: 55 faces and Random in its 8 by 8 box, 64-pixel tiles at 1280x720")
{
	const art::Board board = GameBoard();
	CHECK(board.rows == 8);
	CHECK(board.columns == 8);
	CHECK(board.cells.size() == 56u);
	const auto random = std::find_if(board.cells.begin(), board.cells.end(), [](const art::BoardCell& c) { return c.id == art::kRandomCell; });
	REQUIRE(random != board.cells.end());
	CHECK(random->row == 1);
	CHECK(random->column == 1);
	const BoardGeometry geometry = FitBoard(board, 24, 90, 828, 560, 6);
	CHECK(geometry.tile == 64);
	CHECK(geometry.pitch == 70);
	CHECK(geometry.left == 161); // the board centred in its area
	// A layout with no Random (a damaged one gives the roster eight across) ends on Random.
	const art::Board fallback = WithRandom(art::PlaceOnBoard({}, roster::FighterCount(), [](std::string_view) { return -1; }, {}));
	CHECK(fallback.cells.back().id == art::kRandomCell);
	CHECK(fallback.cells.back().row == 6);
	CHECK(fallback.cells.back().column == 7);
	CHECK(fallback.rows == 7);
}

TEST_CASE("what a pick may hold: the player's board has Random and the stage where the room lets them; the dummy's neither")
{
	const auto random = [](const art::Board& board) {
		return std::count_if(board.cells.begin(), board.cells.end(), [](const art::BoardCell& c) { return c.id == art::kRandomCell; });
	};
	const art::Board game = BoardOf(kFighterLayout, roster::FighterCount(), [](int id) { return roster::FighterAt(id)->code; },
		art::kRandomFighterToken);
	CHECK(random(game) == 1); // the game's own "?" cell
	CHECK(random(BoardFor(Whose::Player, game)) == 1);
	CHECK(random(BoardFor(Whose::Dummy, game)) == 0);
	CHECK(BoardFor(Whose::Dummy, game).cells.size() == game.cells.size() - 1);
	const auto noCard = [](const std::vector<MenuEntry>& entries) {
		return std::none_of(entries.begin(), entries.end(), [](const MenuEntry& e) { return e.id == kRandomCard; });
	};
	const PlayerPick pick = Team("RYU", "KEN");
	CHECK(noCard(BoardEntries(BoardFor(Whose::Dummy, game), pick, Slot::Point, RightsOf(Whose::Dummy, true, true, kTeamFills))));
	CHECK(!noCard(BoardEntries(BoardFor(Whose::Player, game), pick, Slot::Point, RightsOf(Whose::Player, true, true, kTeamFills))));
	// The stage: the player's where the room lets them; never the dummy's.
	CHECK(RightsOf(Whose::Player, true, true, kTeamFills).stageMine);
	CHECK(!RightsOf(Whose::Player, true, false, kTeamFills).stageMine);
	CHECK(!RightsOf(Whose::Dummy, true, true, kTeamFills).stageMine);
	CHECK(!RightsOf(Whose::Dummy, false, true, kTeamFills).editable);
	CHECK(RulesOf(Whose::Player).random);
	CHECK(!RulesOf(Whose::Dummy).random);
}

TEST_CASE("the pad moves over the board as its tiles are drawn: along rows, across the empty corners, into the pane")
{
	BoardWalk walk(Team("RYU", "KEN"));
	CHECK(walk.nav.Focus() == Card("RYU"));
	walk.Press(MenuInput::Left);
	CHECK(walk.nav.Focus() == Card("CMY"));
	walk.Press(MenuInput::Left);
	CHECK(walk.nav.Focus() == Card("CNL"));
	walk.Press(MenuInput::Left); // the board's edge
	CHECK(walk.nav.Focus() == Card("CNL"));
	walk.Press(MenuInput::Up); // over the empty cell above Chun-Li, to Random
	CHECK(walk.nav.Focus() == kRandomCard);
	walk.Press(MenuInput::Right);
	CHECK(walk.nav.Focus() == Card("GUL"));
	walk.Press(MenuInput::Up);
	CHECK(walk.nav.Focus() == Card("WHC"));
	walk.Press(MenuInput::Left); // Toro's left is empty: Random, below it
	CHECK(walk.nav.Focus() == kRandomCard);
	for (int i = 0; i < 6; ++i) walk.Press(MenuInput::Right);
	CHECK(walk.nav.Focus() == Card("CHR"));
	walk.Press(MenuInput::Right); // off the board's last column: the head of the slot the board fills, not a row level with the tile
	CHECK(walk.nav.Focus() == kSlots[0].card);
	// Down the pane: each slot's rows under its head, the stage, the button.
	for (const char* next : {kSlots[0].costume, kSlots[0].colour, kSlots[0].gems, kSlots[1].card, kSlots[1].costume, kSlots[1].colour,
			kSlots[1].gems, kStage, kTeamButton}) {
		walk.Press(MenuInput::Down);
		CHECK(walk.nav.Focus() == next);
	}
	// Left on a value row steps it (the focus stays); Left from a head goes back to the board.
	for (int i = 0; i < 7; ++i) walk.Press(MenuInput::Up);
	CHECK(walk.nav.Focus() == kSlots[0].colour);
	walk.Press(MenuInput::Left);
	CHECK(walk.nav.Focus() == kSlots[0].colour);
	walk.Press(MenuInput::Up);
	walk.Press(MenuInput::Up);
	walk.Press(MenuInput::Left);
	CHECK(walk.nav.Focus() == Card("CHR"));
	// Down from Kuro, on the last line, stays.
	BoardWalk last(Team("BLC", "KEN"));
	last.Press(MenuInput::Down);
	CHECK(last.nav.Focus() == Card("BLC"));
}

TEST_CASE("the board's pane lists each slot's head and its Costume, Colours and Gems rows, the stage and the button, each with its place")
{
	PlayerPick pick = Team("RYU", "KEN");
	pick.team.point.costume = 1;
	const std::vector<MenuEntry> entries = PaneEntries(pick, {}, kGemRows);
	CHECK(entries.size() == 10u);
	CHECK(EntryOf(entries, kSlots[0].card)->value == "Ryu");
	CHECK(EntryOf(entries, kSlots[0].costume)->value == CostumeName(1));
	CHECK(EntryOf(entries, kSlots[0].costume)->adjustable);
	CHECK(EntryOf(entries, kSlots[1].gems)->adjustable);
	CHECK_FALSE(EntryOf(entries, kStage)->adjustable);
	// A locked pick shows the rows and steps none: a value row is disabled, the Gems row only opens its page.
	const std::vector<MenuEntry> locked = PaneEntries(pick, {false, true}, kGemRows);
	CHECK_FALSE(EntryOf(locked, kSlots[0].costume)->enabled);
	CHECK_FALSE(EntryOf(locked, kSlots[0].gems)->adjustable);
	// The layout places every entry the pane lists, top to bottom inside the pane, the button at its foot; a short pane
	// keeps them all in.
	for (const float height : {530.f, 300.f, 840.f}) {
		const MenuRect pane{876, 120, 1256, 120 + height};
		const PaneLayout layout = LayOutPane(pane, kSlots, 1);
		REQUIRE(layout.slots.size() == 2u);
		// A tall window should give the room to the portraits and controls, not a hole above the button.
		CHECK(layout.stage.y1 >= layout.button.y0 - height * .08f);
		float foot = pane.y0;
		const auto below = [&](const char* id, const MenuRect& box) {
			CHECK_MESSAGE(EntryOf(entries, id), id);
			CHECK_MESSAGE(box.y0 >= foot, id);
			CHECK_MESSAGE(box.y1 > box.y0, id);
			foot = box.y1;
		};
		for (const SlotBlock& block : layout.slots) {
			CHECK(block.block.y0 == block.head.y0);
			below(block.slot.card, block.head);
			below(block.slot.costume, block.costume);
			below(block.slot.colour, block.colour);
			below(block.slot.gems, block.gems);
			CHECK(block.block.y1 >= block.gems.y1);
		}
		below(kStage, layout.stage);
		below(kTeamButton, layout.button);
		CHECK(layout.button.y1 == pane.y1);
	}
	// A table of pairs' player has their one fighter's block.
	CHECK(LayOutPane(kPane, kOneFighter, 1).slots.size() == 1u);
	CHECK(PaneEntries(pick, RightsOf(Whose::Player, true, true, kOneFighterFills), kGemRows).size() == 6u);
}

TEST_CASE("Right off the end of every row of the board enters the pane at the head of the slot the board fills")
{
	const PlayerPick pick = Team("RYU", "KEN");
	const std::vector<MenuEntry> point = BoardEntries(GameBoard(), pick, Slot::Point, {});
	for (const char* end : {"ALS", "CHR", "JAC", "RAV", "STE", "BOB", "CMG", "BLC"}) CHECK_MESSAGE(EntryOf(point, Card(end))->right == kSlots[0].card, end);
	CHECK(EntryOf(point, Card("RYU"))->right.empty());
	CHECK(EntryOf(BoardEntries(GameBoard(), pick, Slot::Partner, {}), Card("CHR"))->right == kSlots[1].card);
	// A board that ends on Random in a short last row (a damaged layout): Random is that row's end.
	const art::Board fallback = WithRandom(art::PlaceOnBoard({}, roster::FighterCount(), [](std::string_view) { return -1; }, {}));
	CHECK(EntryOf(BoardEntries(fallback, pick, Slot::Point, {}), kRandomCard)->right == kSlots[0].card);
	// A table of pairs' player fills the point alone.
	CHECK(EntryOf(BoardEntries(GameBoard(), pick, Slot::Partner, RightsOf(Whose::Player, true, true, kOneFighterFills)), Card("CHR"))->right
		== kOneFighter[0].card);
}

TEST_CASE("the pane's rows work from the board: Left and Right step, the Gems row and the Stage row open their pages and come back")
{
	PlayerPick pick = Team("RYU", "KEN");
	pick.team.point.gems = pick.team.partner.gems = gems::Choice::None; // the rows' first set
	sf4e::ui::MenuNavigation nav;
	PickerState state;
	Open(SelectionStart::Board, pick, nav, state);
	const Outcome costume = Answer(Adjust(kSlots[0].costume, 1), kBoard, nav, state, pick, {}, {}, kGemRows);
	REQUIRE(costume.store);
	CHECK(costume.store->team.point.costume == 1);
	const Outcome set = Answer(Adjust(kSlots[1].gems, 1), kBoard, nav, state, pick, {}, {}, kGemRows);
	REQUIRE(set.store);
	CHECK(set.store->team.partner.gems == gems::Choice::Preset1);
	CHECK_FALSE(Answer(Adjust(kSlots[0].costume, 1), kBoard, nav, state, pick, {false, true}, {}, kGemRows).store);
	CHECK(nav.Screen() == kBoard);
	CHECK_FALSE(Answer(Activate(kSlots[1].gems), kBoard, nav, state, pick, {}, {}, kGemRows).store);
	CHECK(nav.Screen() == gemchoice::kPage);
	CHECK(nav.Focus() == gemchoice::CardIdOf(Slot::Partner, pick.team.partner.gems));
	nav.Return();
	CHECK(nav.Screen() == kBoard);
	CHECK_FALSE(Answer(Activate(kStage), kBoard, nav, state, pick, {}, {}, kGemRows).close);
	CHECK(nav.Screen() == kStagePage);
	const Outcome stage = Answer(Activate(kRandomStageCard), kStagePage, nav, state, pick, {}, {}, kGemRows);
	CHECK(stage.store);
	CHECK_FALSE(stage.close);
	CHECK(nav.Screen() == kBoard);
}

TEST_CASE("what Select on a card of the board makes, which the pane shows while the card has the focus")
{
	const PlayerPick pick = Team("RYU", "KEN");
	const Looks looks{{Id("GUL"), {Id("GUL"), 2, 7}}};
	const std::optional<PlayerPick> guile = PickedOn(pick, Slot::Point, Card("GUL"), looks, {});
	REQUIRE(guile);
	CHECK(guile->team.point.id == Id("GUL"));
	CHECK(guile->team.point.costume == 2);
	CHECK(guile->team.partner.id == Id("KEN"));
	// A taken card swaps the two; Random fills the point only.
	CHECK(PickedOn(pick, Slot::Point, Card("KEN"), looks, {})->team.partner.id == Id("RYU"));
	CHECK(PickedOn(pick, Slot::Point, kRandomCard, looks, {})->random);
	CHECK_FALSE(PickedOn(pick, Slot::Partner, kRandomCard, looks, {}));
	// A pick that cannot change: none, so the pane shows the stored team and Select saves nothing.
	CHECK_FALSE(PickedOn(pick, Slot::Point, Card("GUL"), looks, {false, true}));
	// No card: none.
	CHECK_FALSE(PickedOn(pick, Slot::Point, kSlots[0].costume, looks, {}));
	CHECK_FALSE(PickedOn(pick, Slot::Point, kTeamButton, looks, {}));
}

TEST_CASE("saving the point marks the partner; completing the team focuses the pane without leaving the board")
{
	PlayerPick pick = Team("RYU", "KEN");
	sf4e::ui::MenuNavigation nav;
	PickerState state;
	Looks looks{{Id("GUL"), {Id("GUL"), 2, 7}}};
	Open(SelectionStart::Board, pick, nav, state);
	CHECK(state.marked == Slot::Point);
	CHECK(nav.Focus() == Card("RYU"));
	Outcome outcome = Answer(Activate(Card("GUL")), kBoard, nav, state, pick, {}, looks, kGemRows);
	REQUIRE(outcome.store);
	CHECK_FALSE(outcome.close);
	// Guile in the look he last wore; Ken stays the partner, and the board now fills the partner, on Ken.
	CHECK(outcome.store->team.point == picks::SfxtFighter{Id("GUL"), 2, 7});
	CHECK(outcome.store->team.partner.id == Id("KEN"));
	CHECK(state.marked == Slot::Partner);
	CHECK(nav.Screen() == kBoard);
	CHECK(nav.Focus() == Card("KEN"));
	pick = *outcome.store;
	outcome = Answer(Activate(Card("CNL")), kBoard, nav, state, pick, {}, looks, kGemRows);
	REQUIRE(outcome.store);
	CHECK(outcome.store->team.partner.id == Id("CNL"));
	CHECK(nav.Screen() == kBoard);
	CHECK_FALSE(outcome.close);
	CHECK(nav.Focus() == kSlots[0].costume);
	CHECK(state.marked == Slot::Point);
	// The partner's own card keeps the partner and goes on, as every card does something.
	PlayerPick kept = Team("RYU", "KEN");
	state.marked = Slot::Partner;
	nav.Home();
	outcome = Answer(Activate(Card("KEN")), kBoard, nav, state, kept, {}, {}, kGemRows);
	REQUIRE(outcome.store);
	CHECK(*outcome.store == kept);
	CHECK(nav.Screen() == kBoard);
	CHECK(nav.Focus() == kSlots[0].costume);
}

TEST_CASE("at a table of pairs the player picks one fighter: the point alone, saved as the whole pick")
{
	const PlayerPick pick = Team("RYU", "KEN");
	Rights rights = RightsOf(Whose::Player, true, true, kOneFighterFills);
	const std::vector<MenuEntry> pane = PaneEntries(pick, rights, kGemRows);
	const auto slot = [&](const char* id) { return std::count_if(pane.begin(), pane.end(), [&](const MenuEntry& e) { return e.id == id; }); };
	CHECK(slot(kSlots[0].card) == 1);
	CHECK(slot(kSlots[1].card) == 0);
	CHECK(slot(kSlots[0].gems) == 1);
	CHECK(slot(kSlots[1].gems) == 0);
	// The partner's fighter is not taken: the player's own fighter may be anyone.
	CHECK(std::string(BadgeOf(Card("RYU"), pick, kOneFighter)) == "YOU");
	CHECK(BadgeOf(Card("KEN"), pick, kOneFighter) == nullptr);
	// Saving the point is the whole pick: focus that fighter's pane.
	sf4e::ui::MenuNavigation nav;
	PickerState state;
	Open(SelectionStart::Board, pick, nav, state);
	const Outcome outcome = Answer(Activate(Card("GUL")), kBoard, nav, state, pick, rights, {}, kGemRows);
	REQUIRE(outcome.store);
	CHECK(outcome.store->team.point.id == Id("GUL"));
	CHECK(state.marked == Slot::Point);
	CHECK(nav.Screen() == kBoard);
	CHECK(nav.Focus() == kOneFighter[0].costume);
	// The team page lists that fighter's rows alone.
	for (const MenuEntry& row : TeamRows(*outcome.store, rights, kGemRows)) CHECK(SlotOfRow(row.id) != std::optional<Slot>(Slot::Partner));
}

TEST_CASE("the other slot's fighter is a taken tile: Select swaps the two, each in their own look")
{
	PlayerPick pick = Team("RYU", "KEN");
	pick.team.point.costume = 1;
	pick.team.partner.colour = 3;
	const std::vector<sf4e::ui::MenuEntry> entries = BoardEntries(GameBoard(), pick, Slot::Point, {});
	CHECK(EntryOf(entries, Card("KEN"))->hint == words::kSwap);
	CHECK(EntryOf(entries, Card("KEN"))->detail == words::kSwaps);
	CHECK(EntryOf(entries, Card("RYU"))->detail == words::kKeeps);
	CHECK(std::string(BadgeOf(Card("RYU"), pick, kSlots)) == "POINT");
	CHECK(std::string(BadgeOf(Card("KEN"), pick, kSlots)) == "PARTNER");
	CHECK(BadgeOf(Card("GUL"), pick, kSlots) == nullptr);
	const PlayerPick swapped = WithFighter(pick, Slot::Point, Id("KEN"), {});
	CHECK(swapped.team.point == picks::SfxtFighter{Id("KEN"), 0, 3, gems::kDefaultChoice});
	CHECK(swapped.team.partner == picks::SfxtFighter{Id("RYU"), 1, 0, gems::kDefaultChoice});
	CHECK(WithFighter(pick, Slot::Partner, Id("RYU"), {}).team == swapped.team);
}

TEST_CASE("Random fills the point only, and a fighter chosen for the point ends it")
{
	PlayerPick pick = Team("RYU", "KEN");
	sf4e::ui::MenuNavigation nav;
	PickerState state;
	Open(SelectionStart::Board, pick, nav, state);
	const art::Board board = GameBoard();
	const std::vector<sf4e::ui::MenuEntry> pointBoard = BoardEntries(board, pick, Slot::Point, {});
	CHECK(EntryOf(pointBoard, kRandomCard)->enabled);
	const Outcome outcome = Answer(Activate(kRandomCard), kBoard, nav, state, pick, {}, {}, kGemRows);
	REQUIRE(outcome.store);
	CHECK(outcome.store->random);
	CHECK(outcome.store->team == pick.team);
	CHECK(state.marked == Slot::Partner);
	pick = *outcome.store;
	CHECK(CardOf(pick, Slot::Point) == kRandomCard);
	CHECK(std::string(BadgeOf(kRandomCard, pick, kSlots)) == "POINT");
	CHECK(BadgeOf(Card("RYU"), pick, kSlots) == nullptr);
	// With the partner marked, Random cannot be chosen, and says why.
	const std::vector<sf4e::ui::MenuEntry> partnerBoard = BoardEntries(board, pick, Slot::Partner, {});
	const sf4e::ui::MenuEntry* random = EntryOf(partnerBoard, kRandomCard);
	CHECK_FALSE(random->enabled);
	CHECK(random->detail == words::kRandomPointOnly);
	CHECK_FALSE(Answer(Activate(kRandomCard), kBoard, nav, state, pick, {}, {}, kGemRows).store);
	CHECK_FALSE(WithFighter(pick, Slot::Point, Id("GUL"), {}).random);
	CHECK(WithFighter(pick, Slot::Partner, Id("GUL"), {}).random);
	// The last roll stands for no card: it is no taken tile, and the partner may be that fighter.
	CHECK(EntryOf(partnerBoard, Card("RYU"))->detail == words::kSavesPartner);
	const PlayerPick rolledPartner = WithFighter(pick, Slot::Partner, Id("RYU"), {});
	CHECK(rolledPartner.team.partner.id == Id("RYU"));
	CHECK(rolledPartner.random);
	CHECK(picks::ValidTeam(rolledPartner.team));
}

TEST_CASE("the team page: both fighters' costume, colour and Gems rows, and Floor only for a stage with floors")
{
	using roster::Floors;
	PlayerPick pick = Team("RYU", "PCM");
	pick.team.point.gems = pick.team.partner.gems = gems::Choice::None; // the rows' first set
	pick.stage = roster::StageChoice(roster::StageIdOf("UWZ"), Floors::All());
	std::vector<sf4e::ui::MenuEntry> rows = TeamRows(pick, {}, kGemRows);
	for (const SlotRows& slot : kSlots)
		for (const char* id : {slot.fighter, slot.costume, slot.colour}) CHECK_MESSAGE(EntryOf(rows, id), id);
	CHECK(EntryOf(rows, kSlots[0].costume)->enabled);
	CHECK_FALSE(EntryOf(rows, kSlots[1].costume)->enabled); // Pac-Man has one costume
	CHECK(EntryOf(rows, kSlots[1].colour)->choices.size() == static_cast<std::size_t>(looks::kColourChoices));
	// Each Gems row steps the sets its row offers and opens the editor (Select), showing the member's set.
	for (const SlotRows& slot : kSlots) {
		const sf4e::ui::MenuEntry* gemsRow = EntryOf(rows, slot.gems);
		REQUIRE_MESSAGE(gemsRow, slot.gems);
		CHECK(gemsRow->adjustable);
		CHECK(gemsRow->opens);
		CHECK(gemsRow->value == "No gems");
	}
	CHECK_FALSE(EntryOf(rows, kFloor));
	for (const char* code : {"JUR", "HFP", "MSR"}) {
		// All floors first (the game's own default), then each floor.
		pick.stage = roster::StageChoice(roster::StageIdOf(code), Floors::All());
		const std::vector<sf4e::ui::MenuEntry> withFloors = TeamRows(pick, {}, kGemRows);
		const sf4e::ui::MenuEntry* floor = EntryOf(withFloors, kFloor);
		REQUIRE_MESSAGE(floor, code);
		CHECK(floor->value == words::kAllFloors);
		CHECK(floor->choices.size() == static_cast<std::size_t>(roster::StageAt(roster::StageIdOf(code))->floors + 1));
		pick.stage = roster::StageChoice(roster::StageIdOf(code), Floors::Fixed(0));
		CHECK(EntryOf(TeamRows(pick, {}, kGemRows), kFloor)->value == "1");
	}
	pick.stage = catalog::kRandomStage;
	const std::vector<sf4e::ui::MenuEntry> random = TeamRows(pick, {}, kGemRows);
	CHECK_FALSE(EntryOf(random, kFloor));
	// Left and Right step in range and are stored; the floor only where the stage is this player's.
	sf4e::ui::MenuNavigation nav;
	PickerState state;
	pick.stage = roster::StageChoice(roster::StageIdOf("MSR"), Floors::All());
	Outcome outcome = Answer(Adjust(kFloor, 1), kTeam, nav, state, pick, {}, {}, kGemRows);
	REQUIRE(outcome.store);
	CHECK(roster::StageFloorOf(outcome.store->stage)->floors == Floors::Fixed(0));
	pick.stage = roster::StageChoice(roster::StageIdOf("MSR"), Floors::Fixed(0));
	outcome = Answer(Adjust(kFloor, -1), kTeam, nav, state, pick, {}, {}, kGemRows);
	CHECK(roster::StageFloorOf(outcome.store->stage)->floors == Floors::All());
	CHECK_FALSE(Answer(Adjust(kFloor, 1), kTeam, nav, state, pick, {true, false}, {}, kGemRows).store);
	pick.team.point.costume = 2;
	outcome = Answer(Adjust(kSlots[0].costume, 1), kTeam, nav, state, pick, {}, {}, kGemRows);
	CHECK(outcome.store->team.point.costume == 2);
	outcome = Answer(Adjust(kSlots[1].colour, -1), kTeam, nav, state, pick, {}, {}, kGemRows);
	CHECK(outcome.store->team.partner.colour == 0);
	CHECK_FALSE(Answer(Adjust(kSlots[0].colour, 1), kTeam, nav, state, pick, {false, true}, {}, kGemRows).store);
	// Left and Right step a member's set along the row, held at the ends.
	outcome = Answer(Adjust(kSlots[1].gems, 1), kTeam, nav, state, pick, {}, {}, kGemRows);
	REQUIRE(outcome.store);
	CHECK(outcome.store->team.partner.gems == gems::Choice::Preset1);
	pick.team.partner.gems = gems::Choice::Preset2;
	CHECK(Answer(Adjust(kSlots[1].gems, 1), kTeam, nav, state, pick, {}, {}, kGemRows).store->team.partner.gems == gems::Choice::Preset2);
	// Select opens the Gems page on that fighter's row, a locked pick's too (it shows, and changes nothing).
	for (const Rights rights : {Rights{}, Rights{false, true}}) {
		nav.Home();
		nav.Push(kTeam);
		CHECK_FALSE(Answer(Activate(kSlots[1].gems), kTeam, nav, state, pick, rights, {}, kGemRows).store);
		CHECK(nav.Screen() == gemchoice::kPage);
		CHECK(nav.Focus() == gemchoice::CardIdOf(Slot::Partner, pick.team.partner.gems));
	}
	CHECK(EntryOf(TeamRows(pick, {}, kGemRows), kSlots[0].gems)->hint == "Choose");
	CHECK_FALSE(EntryOf(TeamRows(pick, {false, true}, kGemRows), kSlots[0].gems)->adjustable);
	// Point and Partner open the board with that slot marked; Done closes.
	nav.Push(kTeam);
	CHECK_FALSE(Answer(Activate(kSlots[1].fighter), kTeam, nav, state, pick, {}, {}, kGemRows).close);
	CHECK(nav.Screen() == kBoard);
	CHECK(state.marked == Slot::Partner);
	CHECK(nav.Focus() == Card("PCM"));
	CHECK(Answer(Activate(kDone), kTeam, nav, state, pick, {}, {}, kGemRows).close);
}

TEST_CASE("the stage page: Random first, then the game's own order, and only the seat that owns the stage chooses")
{
	const art::Board stages =
		BoardOf(kStageLayout, roster::StageCount(), [](int id) { return roster::StageAt(id)->code; }, art::kRandomStageToken);
	const std::vector<int> order = StageOrder(stages);
	std::vector<std::string> codes;
	for (const int stage : order) codes.emplace_back(roster::StageAt(stage)->code);
	CHECK(codes == std::vector<std::string>{"JUR", "DET", "UWZ", "HFP", "MSR", "MAD", "BFU", "ELV", "ANT", "PDB", "TRN"});
	CHECK(StageOrder({}).size() == roster::StageCount()); // no board: const.lua's order
	const std::vector<sf4e::ui::MenuEntry> mine = StageCards(order, {});
	CHECK(mine.front().id == kRandomStageCard);
	CHECK(mine.size() == order.size() + 1);
	const std::vector<sf4e::ui::MenuEntry> theirs = StageCards(order, {true, false});
	CHECK(std::none_of(theirs.begin(), theirs.end(), [](const sf4e::ui::MenuEntry& e) { return e.enabled; }));
	CHECK(theirs.front().detail == sf4e::loc::T("selection.only_p1_stage"));

	PlayerPick pick = Team("RYU", "KEN");
	pick.stage = roster::StageChoice(roster::StageIdOf("MSR"), roster::Floors::Fixed(2));
	sf4e::ui::MenuNavigation nav;
	PickerState state;
	nav.Push(kTeam);
	CHECK_FALSE(Answer(Activate(kStage), kTeam, nav, state, pick, {true, false}, {}, kGemRows).store);
	CHECK(nav.Screen() == kStagePage); // P2 sees the cards
	CHECK(nav.Focus() == StageCardOf(pick.stage));
	CHECK_FALSE(Answer(Activate(StageCardOf(roster::StageChoice(roster::StageIdOf("UWZ"), roster::Floors::All()))), kStagePage, nav, state, pick,
		{true, false}, {}, kGemRows).store);
	// P1: the same stage keeps its floor choice, another starts with all its floors; the page goes back to the team.
	Outcome outcome = Answer(Activate(StageCardOf(pick.stage)), kStagePage, nav, state, pick, {}, {}, kGemRows);
	CHECK(outcome.store->stage == pick.stage);
	CHECK(nav.Screen() == kTeam);
	nav.Push(kStagePage);
	outcome = Answer(Activate(StageCardOf(roster::StageChoice(roster::StageIdOf("JUR"), roster::Floors::Fixed(1)))), kStagePage, nav, state, pick, {}, {}, kGemRows);
	CHECK(outcome.store->stage == roster::StageChoice(roster::StageIdOf("JUR"), roster::Floors::All()));
	nav.Push(kStagePage);
	outcome = Answer(Activate(kRandomStageCard), kStagePage, nav, state, pick, {}, {}, kGemRows);
	CHECK(outcome.store->stage == catalog::kRandomStage);
	CHECK_FALSE(outcome.close);
}

TEST_CASE("every roster fighter in either slot makes a pick the codec writes and reads back")
{
	const PlayerPick base = Team("RYU", "KEN");
	for (int fighter = 0; fighter < roster::FighterCount(); ++fighter) {
		for (const SlotRows& slot : kSlots) {
			CAPTURE(fighter);
			CAPTURE(slot.name);
			const PlayerPick pick = WithFighter(base, slot.slot, fighter, {});
			CHECK((pick.team.*slot.member).id == fighter);
			CHECK(pick.team.point.id != pick.team.partner.id);
			const sf4e::selection::Pick wire = picks::ToPick(pick.team);
			CHECK(picks::ValidPick(wire));
			CHECK(ember::Catalog().validPick(wire, false));
			CHECK(picks::FromPick(wire) == pick.team);
		}
	}
}

TEST_CASE("each way the shell opens the picker starts on its page, and the change it was opened for closes it")
{
	PlayerPick pick = Team("RYU", "KEN");
	pick.stage = roster::StageChoice(roster::StageIdOf("UWZ"), roster::Floors::All());
	sf4e::ui::MenuNavigation nav;
	PickerState state;
	// The room's Fighter: point, then partner, then the team pane.
	Open(SelectionStart::Roster, pick, nav, state);
	CHECK(nav.Screen() == kBoard);
	pick = *Answer(Activate(Card("GUL")), kBoard, nav, state, pick, {}, {}, kGemRows).store;
	CHECK_FALSE(Answer(Activate(Card("ABL")), kBoard, nav, state, pick, {}, {}, kGemRows).close);
	CHECK(nav.Screen() == kBoard);
	CHECK(nav.Focus() == kSlots[0].costume);
	// The table's Partner: the board on the partner.
	Open(SelectionStart::Ultras, pick, nav, state);
	CHECK(state.marked == Slot::Partner);
	CHECK(nav.Focus() == Card("KEN"));
	CHECK(Answer(Activate(Card("CNL")), kBoard, nav, state, pick, {}, {}, kGemRows).close);
	// The table's Stage: the stage page over the team page; a stage closes it, and so does Back from it.
	Open(SelectionStart::Stage, pick, nav, state);
	CHECK(nav.Screen() == kStagePage);
	CHECK(nav.Focus() == StageCardOf(pick.stage));
	CHECK(Answer(Activate(kRandomStageCard), kStagePage, nav, state, pick, {}, {}, kGemRows).close);
	sf4e::ui::MenuAction back;
	back.kind = sf4e::ui::MenuAction::Returned;
	CHECK(Answer(back, kStagePage, nav, state, pick, {}, {}, kGemRows).close);
	// The table's costume: the team page on the point's costume; Back from it closes, a step does not.
	Open(SelectionStart::Costumes, pick, nav, state);
	CHECK(nav.Screen() == kTeam);
	CHECK(nav.Focus() == kSlots[0].costume);
	CHECK_FALSE(Answer(Adjust(kSlots[0].costume, 1), kTeam, nav, state, pick, {}, {}, kGemRows).close);
	CHECK(Answer(back, kTeam, nav, state, pick, {}, {}, kGemRows).close);
	// The room bar's Gems: the Gems page on the point's row, over the team page; Back from it closes (SfxtGemChoiceTests).
	Open(SelectionStart::Options, pick, nav, state);
	CHECK(nav.Screen() == gemchoice::kPage);
	CHECK(nav.Focus() == gemchoice::CardIdOf(Slot::Point, pick.team.point.gems));
	CHECK(state.startPage == gemchoice::kPage);
	nav.Return();
	CHECK(nav.Screen() == kTeam);
	CHECK(nav.Focus() == kSlots[0].gems);
	// From the board (Home's Fighter select), Back from the team page goes back to the board.
	Open(SelectionStart::Board, pick, nav, state);
	nav.Push(kTeam);
	CHECK_FALSE(Answer(back, kTeam, nav, state, pick, {}, {}, kGemRows).close);
}

TEST_CASE("the pick file keeps the team, Random, the stage and every fighter's last look")
{
	StoredPicks stored;
	stored.pick = Team("KAZ", "NIN");
	stored.pick.team.point.costume = 2;
	stored.pick.team.point.colour = 3;
	stored.pick.random = true;
	stored.pick.stage = roster::StageChoice(roster::StageIdOf("JUR"), roster::Floors::Fixed(1));
	stored.looks = {{Id("KAZ"), {Id("KAZ"), 2, 3}}, {Id("GUL"), {Id("GUL"), 1, 4}}};
	const nlohmann::json text = PickJson(stored);
	CHECK(text.dump().find("\"GUL\"") != std::string::npos);
	const StoredPicks back = PickFromJson(text);
	CHECK(back.pick == stored.pick);
	// All floors is written as "all"; a file from before the choice (a number for a one-floor stage) reads as all floors.
	stored.pick.stage = roster::StageChoice(roster::StageIdOf("MSR"), roster::Floors::All());
	CHECK(PickJson(stored).dump().find("\"all\"") != std::string::npos);
	CHECK(PickFromJson(PickJson(stored)).pick.stage == stored.pick.stage);
	CHECK(PickFromJson(nlohmann::json::parse(R"({"stage": {"code": "UWZ", "floor": 0}})")).pick.stage ==
	      roster::StageChoice(roster::StageIdOf("UWZ"), roster::Floors::All()));
	CHECK(PickFromJson(nlohmann::json::parse(R"({"stage": {"code": "MSR"}})")).pick.stage == roster::StageChoice(roster::StageIdOf("MSR"), roster::Floors::All()));
	CHECK(back.looks == stored.looks);
	CHECK(LookIn(back.looks, Id("GUL")) == picks::SfxtFighter{Id("GUL"), 1, 4});
	CHECK(LookIn(back.looks, Id("RYU")) == picks::SfxtFighter{Id("RYU"), 0, 0, gems::kDefaultChoice});
	stored.pick.stage = catalog::kRandomStage;
	CHECK(PickFromJson(PickJson(stored)).pick.stage == catalog::kRandomStage);
	// A look the fighter cannot wear is its first; one of a fighter the roster lacks is dropped.
	const StoredPicks odd = PickFromJson(nlohmann::json::parse(R"({"looks":{"PCM":{"costume":2,"colour":5},"XXX":{"costume":0}}})"));
	CHECK(odd.looks.size() == 1u);
	CHECK(LookIn(odd.looks, Id("PCM")) == picks::SfxtFighter{Id("PCM"), 0, 0, gems::kDefaultChoice});
}

TEST_CASE("the shared screens' steps: the point's colour held at its ends, the partner stepping past the point")
{
	PlayerPick pick = Team("RYU", "KEN");
	pick.team.point.colour = looks::kColourChoices - 1;
	CHECK(WithColourStep(pick, Slot::Point, 1).team.point.colour == looks::kColourChoices - 1);
	CHECK(WithColourStep(pick, Slot::Point, -1).team.point.colour == looks::kColourChoices - 2);
	CHECK(WithColourStep(Team("RYU", "KEN"), Slot::Point, -1).team.point.colour == 0);
	CHECK(WithColourStep(pick, Slot::Partner, 2).team.partner.colour == 2);
	// The fighter after the partner in id order, never the point, in the look last worn.
	const PlayerPick beside = Team("RYU", "KEN");
	Looks looks;
	const int next = beside.team.partner.id + 1 == beside.team.point.id ? beside.team.partner.id + 2 : beside.team.partner.id + 1;
	looks[next] = picks::SfxtFighter{next, 1, 3};
	const PlayerPick stepped = WithPartnerStep(beside, 1, looks);
	CHECK(stepped.team.partner.id == next);
	CHECK(stepped.team.partner.costume == 1);
	CHECK(stepped.team.partner.colour == 3);
	CHECK(stepped.team.point == beside.team.point);
	CHECK(WithPartnerStep(stepped, -1, looks).team.partner.id == beside.team.partner.id);
	for (int delta : {1, 7, 30, -5}) CHECK(WithPartnerStep(beside, delta, looks).team.partner.id != beside.team.point.id);
}

namespace {

// A unit of the gems `ids`, the rest of its slots empty.
gems::Unit UnitOf(std::initializer_list<std::uint16_t> ids)
{
	gems::Unit unit = gems::kEmptyUnit;
	std::copy(ids.begin(), ids.end(), unit.begin());
	return unit;
}

// A file whose "gemSets" holds `entries` (JSON text) for Ryu.
StoredPicks FileWithRyuSets(const char* entries)
{
	nlohmann::json file = nlohmann::json::object();
	file["gemSets"]["RYU"] = nlohmann::json::parse(entries);
	return PickFromJson(file);
}

// Ryu's five sets as a file reads them; five empty ones where it keeps none.
FighterGemSets RyuSetsRead(const char* entries)
{
	const StoredPicks stored = FileWithRyuSets(entries);
	const auto found = stored.gemSets.find(Id("RYU"));
	return found == stored.gemSets.end() ? FighterGemSets{} : found->second;
}

} // namespace

TEST_CASE("the pick file keeps several fighters' gem sets, names and gems, beside the pick")
{
	StoredPicks stored;
	stored.pick = Team("RYU", "KEN");
	stored.pick.team.point.gems = gems::OwnChoice(2);
	stored.gemSets[Id("RYU")][1] = {"Rushdown", UnitOf({1, 131})};
	stored.gemSets[Id("RYU")][4] = {"", UnitOf({19, 1, 2})}; // three gems, unnamed
	stored.gemSets[Id("KEN")][0] = {"Only a name", gems::kEmptyUnit};
	stored.gemSets[Id("GUL")][3] = {"Assists", UnitOf({514, 1, 2})};
	const nlohmann::json text = PickJson(stored);

	const nlohmann::json& ryu = text["gemSets"]["RYU"];
	REQUIRE(ryu.is_array());
	CHECK(ryu.size() == 5u);
	CHECK(ryu[1]["name"] == "Rushdown");
	CHECK(ryu[1]["gems"] == nlohmann::json::array({1, 131}));
	CHECK_FALSE(ryu[4].contains("name"));
	CHECK(ryu[4]["gems"] == nlohmann::json::array({19, 1, 2}));
	CHECK_FALSE(text["gemSets"]["KEN"][std::size_t{0}].contains("gems"));

	const StoredPicks back = PickFromJson(text);
	CHECK(back.gemSets == stored.gemSets);
	// The pick beside them still round trips, a fighter's gem choice with it.
	CHECK(back.pick.team == stored.pick.team);
	CHECK(back.pick.team.point.gems == gems::OwnChoice(2));
}

TEST_CASE("an empty set is {} in the file, and a fighter with no set at all is not written")
{
	StoredPicks stored;
	stored.gemSets[Id("RYU")][2] = {"Mine", UnitOf({1})};
	const nlohmann::json ryu = PickJson(stored)["gemSets"]["RYU"];
	for (const int empty : {0, 1, 3, 4}) {
		CHECK(ryu[empty].is_object());
		CHECK(ryu[empty].empty());
	}
	const FighterGemSets& back = PickFromJson(PickJson(stored)).gemSets.at(Id("RYU"));
	for (const int empty : {0, 1, 3, 4}) CHECK(back[empty] == GemSet{});

	StoredPicks none;
	none.gemSets[Id("KEN")] = FighterGemSets{};
	CHECK_FALSE(PickJson(none).contains("gemSets"));
	CHECK_FALSE(PickJson(StoredPicks{}).contains("gemSets"));
}

TEST_CASE("a file from before gem sets loads with no sets, and its pick intact")
{
	const StoredPicks old = PickFromJson(nlohmann::json::parse(R"({
		"point": {"fighter": "KAZ", "costume": 1, "colour": 2},
		"partner": {"fighter": "NIN", "costume": 0, "colour": 0},
		"random": false,
		"looks": {"KAZ": {"costume": 1, "colour": 2}}
	})"));
	CHECK(old.gemSets.empty());
	CHECK(old.pick.team.point.id == Id("KAZ"));
	CHECK(old.pick.team.point.costume == 1);
	CHECK(old.pick.team.point.colour == 2);
	CHECK(old.pick.team.partner.id == Id("NIN"));
	CHECK(old.looks.size() == 1u);
	CHECK(old.pick.team.point.gems == gems::kDefaultChoice); // never chosen: the Attack set
}

TEST_CASE("a fighter's gems start on the Attack set; an old file's No gems becomes it, a chosen set stays")
{
	CHECK(gems::kDefaultChoice == gems::Choice::Standard1);
	CHECK(PlayerPick{}.team.point.gems == gems::kDefaultChoice);
	CHECK(PlayerPick{}.team.partner.gems == gems::kDefaultChoice);
	CHECK(LookIn({}, Id("RYU")).gems == gems::kDefaultChoice); // a fighter newly picked
	CHECK(picks::SfxtFighter{}.gems == gems::Choice::None);    // the codec's own fighter carries nothing
	const StoredPicks old = PickFromJson(nlohmann::json::parse(R"({
		"point": {"fighter": "RYU", "costume": 0, "colour": 0, "gems": 0},
		"partner": {"fighter": "KEN", "costume": 0, "colour": 0, "gems": 2},
		"looks": {"GUL": {"costume": 0, "colour": 0, "gems": 0}}
	})"));
	CHECK(old.pick.team.point.gems == gems::kDefaultChoice);
	CHECK(old.pick.team.partner.gems == gems::StandardChoice(1));
	CHECK(old.looks.at(Id("GUL")).gems == gems::kDefaultChoice);

	StoredPicks chosen = old;
	chosen.pick.team.point.gems = gems::Choice::None;
	const nlohmann::json text = PickJson(chosen);
	CHECK(text["point"]["gemChoice"] == 0);
	CHECK_FALSE(text["point"].contains("gems"));
	CHECK(PickFromJson(text).pick.team.point.gems == gems::Choice::None); // chosen since: kept
	CHECK(PickFromJson(text).pick.team.partner.gems == gems::StandardChoice(1));

	// A twin partner the codec replaces is a fighter newly picked: the default set, whatever the twin chose.
	const PlayerPick twin = PickFromJson(nlohmann::json::parse(
		R"({"point": {"fighter": "RYU", "gemChoice": 0}, "partner": {"fighter": "RYU", "gemChoice": 0}})")).pick;
	CHECK(twin.team.point.gems == gems::Choice::None);
	CHECK(twin.team.partner.id != twin.team.point.id);
	CHECK(twin.team.partner.gems == gems::kDefaultChoice);
}

TEST_CASE("a set's name is cut at 24 bytes, never inside a UTF-8 sequence")
{
	const auto nameRead = [](const std::string& name) {
		nlohmann::json entry = nlohmann::json::object();
		entry["name"] = name;
		const std::string entries = nlohmann::json::array({entry}).dump();
		return FileWithRyuSets(entries.c_str()).gemSets.at(Id("RYU"))[0].name;
	};
	const std::string e = "\xc3\xa9";         // two bytes
	const std::string kana = "\xe3\x81\x82";  // three bytes
	const std::string emoji = "\xf0\x9f\x98\x80"; // four bytes
	CHECK(nameRead(std::string(30, 'x')) == std::string(24, 'x'));
	CHECK(nameRead(std::string(24, 'x')) == std::string(24, 'x'));
	CHECK(nameRead(std::string(23, 'x') + e) == std::string(23, 'x'));      // the 2-byte character would end at 25
	CHECK(nameRead(std::string(22, 'x') + e + "tail") == std::string(22, 'x') + e); // ends exactly at 24: kept
	CHECK(nameRead(std::string(22, 'x') + kana) == std::string(22, 'x'));   // the 3-byte one would end at 25
	CHECK(nameRead(std::string(21, 'x') + kana + "tail") == std::string(21, 'x') + kana);
	CHECK(nameRead(std::string(21, 'x') + emoji) == std::string(21, 'x'));  // the 4-byte one would end at 25
	CHECK(nameRead(std::string(10, 'x') + e + e + e + e + e + e + e + e) == std::string(10, 'x') + e + e + e + e + e + e + e);
	CHECK(nameRead(emoji + emoji + emoji + emoji + emoji + emoji + emoji) == emoji + emoji + emoji + emoji + emoji + emoji);
}

TEST_CASE("SetGemSet refuses what the game's rules refuse, a bad index and a bad fighter")
{
	const int ryu = Id("RYU");
	const GemSet twoAssists{"Too dear", UnitOf({514, 518})}; // three slots each: six of five
	CHECK_FALSE(SetGemSet(ryu, 0, twoAssists));
	CHECK_FALSE(SetGemSet(ryu, 0, {"Ghost", UnitOf({9999})}));        // no such gem
	CHECK_FALSE(SetGemSet(ryu, 0, {"Thrice", UnitOf({1, 1, 1})}));    // one gem three times
	const GemSet fine{"Fine", UnitOf({1, 2, 3})};
	CHECK_FALSE(SetGemSet(ryu, -1, fine));
	CHECK_FALSE(SetGemSet(ryu, gems::kOwnSets, fine));
	CHECK_FALSE(SetGemSet(-1, 0, fine));
	CHECK_FALSE(SetGemSet(roster::FighterCount(), 0, fine));
}

TEST_CASE("each malformed gem set in the file reads as the empty set or a part of it, and none throws")
{
	// Not a set: a number, a string, null, an array, a name only of the wrong type.
	for (const char* entries : {"[7]", "[\"x\"]", "[null]", "[[1, 2]]", "[true]", "[{}]"}) CHECK(RyuSetsRead(entries) == FighterGemSets{});
	// A name that is no string is no name; the gems beside it stand.
	CHECK(RyuSetsRead(R"([{"name": 5, "gems": [1]}])")[0] == GemSet{"", UnitOf({1})});
	CHECK(RyuSetsRead(R"([{"name": null}])") == FighterGemSets{});
	// Gems that are no unit are none, the name kept.
	for (const char* gemsValue : {"4", "\"1\"", "null", "{\"0\": 1}", "[1, \"x\"]", "[1, null]", "[1.5]", "[-1]", "[65535]", "[9999]",
	                              "[70000]", "[1, 2, 3, 19, 56, 58]", "[1, 2, 3, 19]", "[1, 1, 1]", "[514, 518]"}) {
		const std::string entries = std::string(R"([{"name": "Keep", "gems": )") + gemsValue + "}]";
		CHECK(RyuSetsRead(entries.c_str())[0] == GemSet{"Keep", gems::kEmptyUnit});
	}
	// Entries past the fifth are dropped; fewer than five leave the rest empty; ids out of order are packed.
	const FighterGemSets many = RyuSetsRead(R"([{}, {}, {}, {}, {"name": "Fifth"}, {"name": "Sixth"}])");
	CHECK(many[4].name == "Fifth");
	CHECK(RyuSetsRead(R"([{"name": "First"}])")[0].name == "First");
	// A fighter whose entries are all empty, one the roster lacks, entries that are no array and "gemSets" itself not an
	// object are no sets at all.
	CHECK(FileWithRyuSets("[{}, {}, 3]").gemSets.empty());
	CHECK(FileWithRyuSets("{\"name\": \"x\"}").gemSets.empty());
	CHECK(FileWithRyuSets("\"x\"").gemSets.empty());
	nlohmann::json ghost = nlohmann::json::object();
	ghost["gemSets"]["ZZZ"] = nlohmann::json::parse(R"([{"name": "Ghost", "gems": [1]}])");
	CHECK(PickFromJson(ghost).gemSets.empty());
	for (const char* notObject : {"5", "null", "[]", "\"x\""}) {
		nlohmann::json file = nlohmann::json::object();
		file["gemSets"] = nlohmann::json::parse(notObject);
		CHECK(PickFromJson(file).gemSets.empty());
	}
	// The rest of the file reads whatever the sets hold.
	nlohmann::json mixed = nlohmann::json::object();
	mixed["random"] = true;
	mixed["gemSets"] = 5;
	CHECK(PickFromJson(mixed).pick.random);
}
