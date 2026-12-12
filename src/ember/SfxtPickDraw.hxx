#pragma once

// SFxT's picker drawn (SfxtSelectionScreen): the board's tiles in the game's own cells, the team pane beside them, the
// team page's pane and the stage cards. What each page lists and does is SfxtPickPages. Every colour is the product's
// theme (v2::Colors), every size logical pixels times the UI scale. A picture still loading shows its ground alone; one
// the game lacks shows a board tile's fighter by name, and elsewhere, where the name is already beside it, the ground
// alone (docs/design/EMBER_PICKER.md, 2.9).
//
// Game thread, inside the shell's menu frame.

#include "ember/SfxtPickPages.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtSelectLayout.hxx"

#include "ui/GameMenu.hxx"

#include <span>
#include <string>
#include <vector>

namespace sfxte::pickdraw {

using sf4e::ui::MenuAction;
using sf4e::ui::MenuEntry;
using sf4e::ui::MenuNavigation;

// The pane beside the board, the team page's rows and the stage cards, as SFV Ember's: as wide as SFV's banner (unscaled),
// at most 0.4 of the body.
constexpr float kPaneWidth = 380;

// A body's area from the cursor, `height` tall, and the pane cut from its right (in pixels, at most 0.4 of the body),
// for each page that draws its own cards (the board, the stage cards, the Gems page).
struct BodyArea {
	ImVec2 origin;
	float width = 0;
	sf4e::ui::v2::Box main, pane;
};
BodyArea LayOutBody(float height, float paneWidth);
// Leaves the cursor where the body started, as a body that placed everything itself must.
void EndBody(const BodyArea& area);

// What the board page shows besides its entries.
struct BoardView {
	const art::Board& board; // with Random's cell (pickpages::WithRandom)
	const PlayerPick& pick;  // the stored team: the tiles' marks and badges
	const PlayerPick& shown; // the pane's team: the stored one, or as Select on the focused card would make it
	pickpages::Slot marked;
	bool editable;
	std::span<const pickpages::SlotRows> filled; // the slots the player fills (pickpages::Fills)
};
// The board, and the team pane on its right (pickpages::LayOutPane): each slot the player fills, its head over its
// Costume, Colours and Gems rows, then the Stage row and "Team and stage". The pane shows the team as Select on the
// focused card would make it. The pad moves by where each entry is drawn (PressEntry places it).
void DrawBoard(const std::vector<MenuEntry>& entries, MenuNavigation& nav, MenuAction& action, float height, const BoardView& view);

// The team page's pane, from the cursor in the room the menu's detail pane gives. While a row of a slot has the focus
// (`focus`, an entry id): that fighter's look as SF4's and SFV Ember's look pages show one, the costume's full-body
// picture over the fighter, the costume, the colours and a custom colour's chips (the owner's own: nothing of it reaches
// another player outside the battle). Otherwise the team, then the stage's card.
void DrawTeamPane(const PlayerPick& pick, const std::string& focus, const pickpages::GemRows& gemRows,
	std::span<const pickpages::SlotRows> filled);

// The stage page: a picture card per entry, as large as all of them fit, the stored stage marked, and the focused stage
// larger in the pane beside them with its floors.
void DrawStageCards(const std::vector<MenuEntry>& entries, MenuNavigation& nav, MenuAction& action, float height,
	const PlayerPick& pick);

} // namespace sfxte::pickdraw
