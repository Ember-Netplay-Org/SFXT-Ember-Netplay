#pragma once

// SFxT's gems drawn in the picker's panes (docs/design/EMBER_GEMS.md, "The editor"): a gem as the game's Gem Customize
// screen tells it, with the game's own pictures (art::GemArt: the category icons, the slot pips, the up and down arrows
// and the clock), and a unit as its pips over its gems. The team page's Gems pane and the gem pages' panes are built of
// them. A picture still loading or missing leaves its place empty: the words beside it say everything.
//
// Game thread, inside the shell's menu frame.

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
// The gem sets page's pane: the set's number and name, then the unit.
void DrawSetPane(const gempages::Editing& editing, const GemSet& set);
// The gem list's pane: the focused gem's sheet in full (`focus`, a list row), then the set as it would be with it.
void DrawListPane(const gempages::Editing& editing, const GemSet& set, const std::string& focus);

} // namespace sfxte::gemdraw
