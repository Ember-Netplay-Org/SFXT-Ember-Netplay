#pragma once

// SFxT's gems drawn in the picker (docs/design/EMBER_GEMS.md): a gem as the game's Gem Customize screen tells it, with the
// game's own pictures (art::GemArt: the category icons, the empty slot, the slot pips, the up and down arrows and the
// clock), and a unit as its pips over its gems. The team page's Gems pane uses DrawUnit; the gem pages (the Gems page,
// the editor and its list) are drawn whole here, each its own body: what it lists on the left, about 60 % of the width,
// and the pane that explains the focused thing on the right, about 40 %, on a ground darker than the menu's backdrop. A
// picture still loading or missing leaves its place empty: the words beside it say everything.
//
// Game thread, inside the shell's menu frame.

#include "ember/SfxtGemChoice.hxx"
#include "ember/SfxtGemPages.hxx"
#include "ember/SfxtGemText.hxx"
#include "ember/SfxtGems.hxx"
#include "ember/SfxtPickStore.hxx"

#include "ui/SelectionArt.hxx"
#include "ui/V2.hxx"

#include <string>
#include <vector>

namespace sfxte::gemdraw {

namespace v2 = sf4e::ui::v2;
using sf4e::ui::MenuAction;
using sf4e::ui::MenuEntry;
using sf4e::ui::MenuNavigation;

// A unit's pips (one per gem in its category's colour, empty ones to gempages::kPlaces), the slots it uses, then each gem's
// sheet, from the top of `room`, cutting what it draws off it: the team page's pane, at that pane's sizes.
void DrawUnit(ImDrawList* draw, v2::Box& room, const gems::Unit& unit, const gemtext::Words& words);

// A unit as the room's table card marks it on the player's own seat (ShellView::ownSeatMarks): each gem's category
// icon, in the unit's order. None for an empty unit.
std::vector<sf4e::ui::SelectionImage> UnitMarks(const gems::Unit& unit);
// The gem list's tab pictures (GameMenu::tabPictures), by gempages::ListTabs's order: none for All, then each
// category's icon.
std::vector<sf4e::ui::SelectionImage> TabPictures();
// The editor's header chip (GameMenu::headerChips): that changes save as they are made, then that the last one was saved,
// or that it was not.
v2::HeaderChip SaveChip(gempages::SaveState saved);

// The Gems page (GameMenu::Body): the shown fighter's cards in a grid as large as fits, Copy sets from game save under
// them, and the focused card's set in the pane. `entries` are gemchoice::Entries of `cards`.
void DrawChoiceCards(const std::vector<MenuEntry>& entries, MenuNavigation& nav, MenuAction& action, float height,
	const std::vector<gemchoice::Card>& cards);
// The editor's set page (GameMenu::Body): Name, each place with its gem, Done and Clear this set, and the set in the pane.
// `entries` are gempages::SetRows of `set`.
void DrawSetPage(const std::vector<MenuEntry>& entries, MenuNavigation& nav, MenuAction& action, float height,
	const gempages::Editing& editing, const GemSet& set);
// What the editor's list draws besides its entries (gempages::ListRows): the gems as listed, the set being edited and
// the search the rows follow.
struct ListView {
	const std::vector<gempages::ListedGem>& listed;
	const gempages::Editing& editing;
	const GemSet& set;
	std::string query;
};
// The editor's list (GameMenu::Body): the search field, the rows under it in a scroll that keeps the focus in sight, and
// the focused row explained in the pane with the set as it would be.
void DrawListPage(const std::vector<MenuEntry>& entries, MenuNavigation& nav, MenuAction& action, float height, const ListView& view);

} // namespace sfxte::gemdraw
