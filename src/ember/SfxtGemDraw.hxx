#pragma once

// SFxT's gems drawn in the picker (docs/design/EMBER_GEMS.md): a gem as the game's Gem Customize screen tells it, with the
// game's own pictures (art::GemArt: the category icons, the slot pips, the up and down arrows and the clock), a unit as
// its pips over its gems, and the Gems page's cards. The team page's Gems pane and the gem pages' panes are built of
// them. A picture still loading or missing leaves its place empty: the words beside it say everything.
//
// Game thread, inside the shell's menu frame.

#include "ember/SfxtGemChoice.hxx"
#include "ember/SfxtGemPages.hxx"
#include "ember/SfxtGemText.hxx"
#include "ember/SfxtGems.hxx"
#include "ember/SfxtPickStore.hxx"

#include "ui/V2.hxx"

#include "ui/SelectionArt.hxx"

#include <string>
#include <vector>

namespace sfxte::gemdraw {

namespace v2 = sf4e::ui::v2;

// A unit's pips (one per gem in its category's colour, empty ones to gempages::kPlaces), the slots it uses, then each gem's
// sheet, from the top of `room`, cutting what it draws off it.
void DrawUnit(ImDrawList* draw, v2::Box& room, const gems::Unit& unit, const gemtext::Words& words);

// A unit as the room's table card marks it on the player's own seat (ShellView::ownSeatMarks): each gem's category
// icon, in the unit's order. None for an empty unit.
std::vector<sf4e::ui::SelectionImage> UnitMarks(const gems::Unit& unit);
// The gem list's tab pictures (GameMenu::tabPictures), by gempages::ListTabs's order: none for All, then each
// category's icon.
std::vector<sf4e::ui::SelectionImage> TabPictures();
// The Gems page: the point's cards over the partner's, each row under its slot and fighter and showing as many cards as
// fit (the page of them that holds the focus, else the marked set), Copy sets from game save under them, and the
// focused set beside them in the game's words. `entries` are gemchoice::Entries of `cards`.
void DrawChoiceCards(const std::vector<sf4e::ui::MenuEntry>& entries, sf4e::ui::MenuNavigation& nav, sf4e::ui::MenuAction& action,
	float height, const std::vector<gemchoice::Card>& cards);
// The gem sets page's pane: the set's number and name, then the unit.
void DrawSetPane(const gempages::Editing& editing, const GemSet& set);
// The gem list's pane: the focused gem's sheet in full (`focus`, a list row), then the set as it would be with it.
void DrawListPane(const gempages::Editing& editing, const GemSet& set, const std::string& focus);

} // namespace sfxte::gemdraw
