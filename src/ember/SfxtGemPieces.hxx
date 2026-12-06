#pragma once

// The pieces the gem pages are drawn with (SfxtGemDraw.hxx): SfxtGemDraw.cxx draws them and the panes, SfxtGemBoards.cxx
// lays out each page's own side (the cards, the set's rows, the list) with them. Sizes are logical pixels times the UI
// scale. Game thread, inside the shell's menu frame.

#include "ember/SfxtGemDraw.hxx"
#include "ember/SfxtPortraits.hxx"

#include <imgui.h>

#include <string>

namespace sfxte::gemdraw::pieces {

float S();

// The mark on the set the room match takes.
constexpr const char* kInUse = "In use";

// A gem page's body, from the cursor, `height` tall: the whole of it shaded darker than the menu's backdrop, the pane cut
// from its right (two fifths of it) on the panel's ground, and the main side left of it.
struct GemBody {
	ImVec2 origin;
	float width = 0;
	v2::Box main, pane;
};
GemBody LayOutGemBody(float height);
// Leaves the cursor where the body started, as a body that placed everything itself must.
void EndGemBody(const GemBody& body);

// A gem's category icon.
art::GemArt IconOf(const gems::GemRecord& gem);
// The game's picture `art`, `side` square at `at`; nothing while it loads or where it is missing.
void Picture(ImDrawList* draw, art::GemArt art, ImVec2 at, float side);
// A place with no gem: the game's empty slot picture, its outline while that is missing.
void EmptySlot(ImDrawList* draw, ImVec2 at, float side);
// A neutral mark of a state ("In use"): a tick and the words on a light ground, `size` text, its top left at `at`.
// Returns its width; BadgeHeight is its height.
float CheckBadge(ImDrawList* draw, ImVec2 at, const std::string& text, float size);
float BadgeWidth(const std::string& text, float size);
float BadgeHeight(float size);
// `text` in `box`, wrapped to its width, in the middle of it where it fits; where it does not, as many whole lines as fit.
void BoxText(ImDrawList* draw, v2::Box box, const std::string& text, float size, ImU32 colour, ImFont* font);
// What a refused or unreachable thing is drawn under: the ink at half strength.
void Dimmed(ImDrawList* draw, v2::Box box);

// The panes, each in `pane`: the Gems page's focused entry (`card` its card; null for the copy), the set the editor is
// on, and the list's focused row with the set as Select would leave it.
void DrawChoicePane(ImDrawList* draw, v2::Box pane, const MenuEntry& focused, const gemchoice::Card* card);
void DrawSetPane(ImDrawList* draw, v2::Box pane, const gempages::Editing& editing, const GemSet& set);
void DrawListPane(ImDrawList* draw, v2::Box pane, const ListView& view, const MenuEntry& focused);

} // namespace sfxte::gemdraw::pieces
