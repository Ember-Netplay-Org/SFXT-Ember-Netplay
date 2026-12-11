#pragma once

// What SFxT's picker (SfxtSelectionScreen) shows and does, apart from drawing: each page's entries, what Select, Left and
// Right do to the team, which slot the board fills, and where the picker opens. Free functions over the library's
// MenuNavigation and the stored pick, with no ImGui call, so a journey through the picker can be walked without a frame
// (tests/ember/SfxtPickerTests.cxx). The pages (docs/design/EMBER_PICKER.md, section 2):
//
//   board ("home")  the game's own select board, Street Fighter left and Tekken right, Random where the game has it;
//                   beside it the team pane: the Point slot over the Partner slot, each with the team page's
//                   Costume, Colours and Gems rows under its head, then the Stage row and "Team and stage", so a
//                   whole team is made without leaving the board. The board fills the marked slot. Saving the point
//                   marks the partner; saving the partner opens the team page (or closes the picker, opened for the
//                   room's Fighter). The fighter the other slot holds is a taken tile: Select swaps the two, each in
//                   their own look. Random fills the point only.
//   team            value rows: each fighter (Select: the board, that slot marked), their costume (Original, Swap,
//                   Alternate) and colour (Own, Second, Custom 1-3) (Left and Right), "Customize colours" (Select:
//                   the game's own colour editor for that fighter, docs/design/EMBER_COSTUMES.md), and their gem set
//                   (Left and Right over the sets the table's rule allows; Select: the Gems page on that fighter's
//                   row, SfxtGemChoice, docs/design/EMBER_GEMS.md); the stage (Select: the stage page), its floor where
//                   it has more than one, Done.
//   stage           Random first, then the game's stages in its own stage-select order; Select stores one and goes
//                   back. Only the seat that owns the stage chooses (out of a room, or P1 in one); the other sees why.
//
// Every change is stored at once (SfxtPickStore), as in SF4 and SFV Ember: there is nothing to confirm.
//
// What the player fills (Fills) is data the pages read, not a mode: a team's two slots, or at a table of pairs (two humans
// a side, docs/design/EMBER_2V2.md 2.2) the one fighter they play, their pick's point ("Your fighter"), whose save is the
// whole pick and whose rows are the team page's alone. The pick keeps its partner, which such a table does not play.

#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtSaveGems.hxx"
#include "ember/SfxtSelectLayout.hxx"

#include "ui/GameMenu.hxx"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sfxte::pickpages {

using sf4e::ui::MenuAction;
using sf4e::ui::MenuEntry;
using sf4e::ui::MenuNavigation;

constexpr const char* kBoard = "home";
constexpr const char* kTeam = "team";
constexpr const char* kStagePage = "stage";

// The board's entries.
constexpr const char* kFighterCard = "fighter-"; // and the fighter's id
constexpr const char* kRandomCard = "random-fighter";
constexpr const char* kTeamButton = "team-and-stage";
// The team page's rows that are not a slot's.
constexpr const char* kStage = "stage";
constexpr const char* kFloor = "floor";
constexpr const char* kDone = "done";
// The stage page's cards.
constexpr const char* kStageCard = "stage-"; // and the stage's id
constexpr const char* kRandomStageCard = "random-stage";

// SFxT's own words, which the shared catalog has no msgid for (an overlay may only replace shared ones): English, as the
// product's overlay is for now.
namespace words {
constexpr const char* kTeam = "Team";
constexpr const char* kTeamAndStage = "Team and stage";
constexpr const char* kTeamAndStageDetail = "Each fighter's costume and color, and the stage.";
constexpr const char* kSavePoint = "Save point";
constexpr const char* kSavePartner = "Save partner";
constexpr const char* kSwap = "Swap";
constexpr const char* kSavesPoint = "Select saves your point fighter.";
constexpr const char* kSavesPartner = "Select saves your partner.";
constexpr const char* kSwaps = "Select swaps Point and Partner.";
constexpr const char* kKeeps = "Select keeps this fighter and goes on.";
constexpr const char* kRandomPoint = "Random picks your point for each game.";
constexpr const char* kRandomPointOnly = "Random picks the point fighter.";
constexpr const char* kMarksSlot = "Select chooses this fighter on the board.";
constexpr const char* kGems = "Gems";
constexpr const char* kMatch = "Match";
constexpr const char* kFloor = "Floor";
constexpr const char* kAllFloors = "All floors";
constexpr const char* kFloors = "floors";
constexpr const char* kRandomStage = "A stage drawn for each game, on all its floors.";
constexpr const char* kOpensBoard = "Select chooses another fighter on the board.";
constexpr const char* kOpensStages = "Select shows every stage.";
constexpr const char* kCustomize = "Customize colours";
constexpr const char* kCustomizeDetail = "Edit this costume's custom colours in the game's own editor. Leave it to come back.";
constexpr const char* kCustomizeLocked = "Take back your Ready to change your colours.";
constexpr const char* kChooseSet = "Choose";
constexpr const char* kShowsSets = " Select shows every set.";

constexpr const char* kCostume = "Costume";
constexpr const char* kColour = "Colours";
constexpr const char* kYourFighter = "Your fighter";
constexpr const char* kSaveFighter = "Save fighter";
constexpr const char* kSavesFighter = "Select saves your fighter.";
constexpr const char* kFighterAndStage = "Fighter and stage";
constexpr const char* kFighterAndStageDetail = "Your fighter's costume and color, and the stage.";
} // namespace words

enum class Slot { Point, Partner };
// A slot's place in what is kept per slot ([0] the point's, [1] the partner's: kSlots, GemRows).
constexpr std::size_t SlotIndex(Slot slot) { return slot == Slot::Point ? 0 : 1; }
// A slot of the team: its pane card on the board, its rows on the team page, its words (its name, Select's hint and
// detail on a board card while it is marked) and its badge on the board.
struct SlotRows {
	Slot slot;
	const char* card;
	const char* fighter;
	const char* costume;
	const char* colour;
	const char* customize;
	const char* gems;
	picks::SfxtFighter picks::SfxtTeam::*member;
	const char* name;
	const char* badge;
	const char* save;  // Select's hint on a board card that fills the slot
	const char* saves; // and its detail
};
inline constexpr SlotRows kSlots[] = {
	{Slot::Point, "slot-point", "point", "point-costume", "point-colour", "point-customize", "point-gems", &picks::SfxtTeam::point,
		"Point", "POINT", words::kSavePoint, words::kSavesPoint},
	{Slot::Partner, "slot-partner", "partner", "partner-costume", "partner-colour", "partner-customize", "partner-gems",
		&picks::SfxtTeam::partner, "Partner", "PARTNER", words::kSavePartner, words::kSavesPartner},
};
// The point as the one fighter a table of pairs' player plays: the point's rows in that fighter's words.
constexpr SlotRows AsOneFighter(SlotRows point)
{
	point.name = words::kYourFighter;
	point.badge = "YOU";
	point.save = words::kSaveFighter;
	point.saves = words::kSavesFighter;
	return point;
}
inline constexpr SlotRows kOneFighter[] = {AsOneFighter(kSlots[0])};

// What the player fills, in the board's order, and the board's button to the page of their rows.
struct Fills {
	std::span<const SlotRows> slots;
	const char* teamButton;
	const char* teamButtonDetail;
	// The rows of `slot` as this player fills it; null for a slot they do not fill.
	const SlotRows* Of(Slot slot) const;
	// The slot filled after `slot`, the one a save of `slot` marks next; null after the last.
	const SlotRows* After(Slot slot) const;
};
// A team: point, then partner.
inline constexpr Fills kTeamFills{kSlots, words::kTeamAndStage, words::kTeamAndStageDetail};
// A table of pairs' player: their one fighter.
inline constexpr Fills kOneFighterFills{kOneFighter, words::kFighterAndStage, words::kFighterAndStageDetail};
// The filled fighters by name, " & " between them: "Ryu & Ken", "Random · Ryu", or "Ryu" for one fighter.
std::string FilledName(const PlayerPick& pick, const Fills& fills);

const SlotRows& RowsOf(Slot slot);
// The slot whose rows (fighter, costume, colour, customize, gems) the team page's entry `id` is, if any.
std::optional<Slot> SlotOfRow(std::string_view id);
// The slot whose Gems row the entry `id` is, if any, and whether it is one.
std::optional<Slot> GemsSlotOf(std::string_view id);
bool IsGemsRow(std::string_view id);
// A costume's name and a colour choice's (roster::CostumeName, looks::ColourName), as the rows step them.
std::string CostumeName(int costume);
std::string ColourName(int colour);
// A member's look in words: "Swap · Custom 2".
std::string LookName(const picks::SfxtFighter& member);

// What may change this frame: the pick (the runtime's canEditSelection) and the stage (out of a room, or as P1 in one);
// and what the player fills (a team, or one fighter at a table of pairs).
struct Rights {
	bool editable = true;
	bool stageMine = true;
	Fills fills = kTeamFills;
};
// The rights `whose` pick has this frame (RulesOf): the pick may change while the runtime lets it (`editable`); the stage
// is its own only where it has one and the room lets this player choose it (`roomStage`); the slots are `fills`.
Rights RightsOf(Whose whose, bool editable, bool roomStage, const Fills& fills);

// What the picker keeps beside its navigation's pages.
struct PickerState {
	Slot marked = Slot::Point;
	// The page it was opened on for one change: Back from it closes the picker. Empty when opened on the board.
	std::string startPage;
	// The change it was opened for closes it once made: the partner saved (the room's Fighter, the table's Partner), or
	// the stage chosen.
	bool closesOnChoice = false;
};

// Each slot's Gems row: the sets it offers this frame (savegems::OptionsFor, No gems first) and the table's rule in a
// sentence. [0] the point's, [1] the partner's.
struct GemRow {
	std::vector<savegems::Option> options;
	std::string rule;
};
using GemRows = std::array<GemRow, 2>;
// The set a slot's member shows: the option of their choice, or No gems (the first) where the row does not offer it.
const savegems::Option& ShownSet(const GemRow& row, gems::Choice choice);

// --- The board ---

// The board with Random's cell where the layout has it, else after its last cell (SF4 Ember's board ends on Random).
art::Board WithRandom(art::Board board);
// The board `whose` pick is chosen on: the game's, with Random where that pick may be Random (RulesOf), and without the
// game's own Random cell where it may not.
art::Board BoardFor(Whose whose, art::Board board);
// The board's card of a fighter id, or of kRandomCell.
std::string CardOf(int boardId);
// What the slot holds on the board: its fighter's id, or kRandomCell for a Random point (the point is then the last
// roll, which no card stands for).
int BoardIdOf(const PlayerPick& pick, Slot slot);
// The board's card of the slot's fighter: Random's for a Random point.
std::string CardOf(const PlayerPick& pick, Slot slot);
// The slot's fighter by name: "Random · Ryu" for a Random point.
std::string NameOf(const PlayerPick& pick, Slot slot);
// The team Select on the board's card `card` makes, with `marked` the slot the board fills: that slot holding the card's
// fighter in the look remembered for them (a taken card swaps the two), or a Random point. None for an entry that is no
// card, for Random's while the partner is marked, and while the pick cannot change.
std::optional<PlayerPick> PickedOn(const PlayerPick& pick, Slot marked, const std::string& card, const Looks& looks, const Rights& rights);
// The board's cards, one per cell in the board's order (key: the fighter's id); a card's detail is what Select does on
// it, for the status line. Right off the end of a row enters the pane at the head of the slot the board fills.
std::vector<MenuEntry> BoardEntries(const art::Board& board, const PlayerPick& pick, Slot marked, const Rights& rights);
// The entries of the pane beside the board, of the team it shows: for each slot the player fills its head (Select marks
// the slot) and the team page's Costume, Colours and Gems rows, then the Stage row and "Team and stage".
std::vector<MenuEntry> PaneEntries(const PlayerPick& shown, const Rights& rights, const GemRows& gemRows);
// Where the board's tiles stand in an area of `width` by `height` from (x, y): square, as large as the area lets them be,
// `gap` apart, the board centred in it. At 1280x720 the shipped board's 8 by 8 cells are 64-pixel tiles 70 apart.
struct BoardGeometry {
	float left = 0, top = 0, pitch = 0, tile = 0;
	sf4e::ui::MenuRect Tile(const art::BoardCell& cell) const;
};
BoardGeometry FitBoard(const art::Board& board, float x, float y, float width, float height, float gap);
// Where the pane's entries (PaneEntries) stand in `pane`, the pane under its heading, at UI scale `scale`: a block per
// filled slot (its head over its Costume, Colours and Gems rows), the Stage row, and "Team and stage" at the foot. The
// blocks and the Stage row give way in height together where the pane is short. The one layout drawing and the pad read.
struct SlotBlock {
	const SlotRows& slot;
	sf4e::ui::MenuRect block, head, costume, colour, gems;
};
struct PaneLayout {
	std::vector<SlotBlock> slots;
	sf4e::ui::MenuRect stage, button;
};
PaneLayout LayOutPane(sf4e::ui::MenuRect pane, std::span<const SlotRows> filled, float scale);
// The badge of the filled slot whose fighter the card is ("POINT", "PARTNER", "YOU"; Random's card for a Random point);
// null on any other.
const char* BadgeOf(const std::string& card, const PlayerPick& pick, std::span<const SlotRows> filled);

// --- The team and stage pages ---

// Whether the row `id` may change now: every row while the pick may (`editable`), the floor only where the stage is this
// player's too.
bool Changes(std::string_view id, const Rights& rights);

std::vector<MenuEntry> TeamRows(const PlayerPick& pick, const Rights& rights, const GemRows& gemRows);
// Every stage in the order of the game's stage-select board, then any it does not place.
std::vector<int> StageOrder(const art::Board& stageBoard);
// Random's card, then a card per stage of `order` (key: the stage's id).
std::vector<MenuEntry> StageCards(const std::vector<int>& order, const Rights& rights);
// The stage page's card of the stage choice.
std::string StageCardOf(std::int64_t choice);
// The stage a choice names, or -1 for Random.
int StageOf(std::int64_t choice);

// --- What the player does ---

// The team with `fighter` in `slot`, in the look last worn (`looks`); the fighter already in the other slot swaps
// places, each keeping their own look. The point chosen by hand is no longer Random.
PlayerPick WithFighter(PlayerPick pick, Slot slot, int fighter, const Looks& looks);
// The slot's colour `delta` choices on, held at the ends: the team page's colour rows, and the shared screens' Color row
// (the point's).
PlayerPick WithColourStep(PlayerPick pick, Slot slot, int delta);
// The partner `delta` fighters on among those that are not the point, wrapping, in the look last worn: the shared screens'
// Ultra row (a room's table calls it Partner).
PlayerPick WithPartnerStep(const PlayerPick& pick, int delta, const Looks& looks);

// What a frame's action did: the pick to store, whether the picker closes, and the slot whose fighter's colours the
// player wants to edit in the game's editor.
struct Outcome {
	std::optional<PlayerPick> store;
	bool close = false;
	std::optional<Slot> customize;
};
// The edit slot (0..2) a visit to the editor opens for a member: their custom colour's, else Custom 1.
int EditSlotOf(const picks::SfxtFighter& member);
// The pick once the editor saved `fighter`'s colours, the editor showing `costume` and edit slot `slot` last: that fighter
// wears that costume in that custom colour. Unchanged when the fighter left the team meanwhile.
PlayerPick WithEditedColours(PlayerPick pick, int fighter, int costume, int slot);
// The action the menu returned on page `screen` (the page drawn), with the pages of `nav` and `state` moved on.
Outcome Answer(const MenuAction& action, const std::string& screen, MenuNavigation& nav, PickerState& state,
	const PlayerPick& pick, const Rights& rights, const Looks& looks, const GemRows& gemRows);
// Where the picker opens for each way the shell opens it (SelectionStart): its pages, focus and state.
void Open(sf4e::ui::SelectionStart start, const PlayerPick& pick, MenuNavigation& nav, PickerState& state);

} // namespace sfxte::pickpages
