#pragma once

// SFxT's gem editor in Ember's picker (docs/design/EMBER_GEMS.md, "The editor"): one of the player's own sets for one
// fighter, built from the game's gem table and described in the game's words. Two pages, opened from the Gems page
// (SfxtGemChoice) on one own set:
//
//   sets   Name (the keyboard), Gem 1-3 (Select: the list for that place), "Clear this set". The pane shows the set: its
//          pips and each gem's sheet.
//   list   Empty, then the gems the game has, under tabs of the game's categories (All, Attack, Defense, Speed,
//          Vitality, Cross Gauge, Assist; LB and RB), each row the gem's name and what sets it off, and where two gems
//          would read alike, what tells them apart. A gem the set cannot take there (the game's rules, gems::Check) is
//          shown disabled with why. Select puts it in and goes back to the next empty place.
//
// A set is kept packed, as the game keeps a unit: emptying a place moves the gems after it up one, and the place says so.
//
// What the pages show and do is pure (rows from a set, a set changed by an action), for the tests; the screen stores the
// set the answer hands back (SetGemSet).

#include "ember/SfxtGemText.hxx"
#include "ember/SfxtGems.hxx"
#include "ember/SfxtPickStore.hxx"

#include "ui/MenuNavigation.hxx"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sfxte::gempages {

using sf4e::ui::MenuAction;
using sf4e::ui::MenuEntry;
using sf4e::ui::MenuNavigation;

constexpr const char* kSetsPage = "gem-sets";
constexpr const char* kListPage = "gem-list";
// The sets page's rows.
constexpr const char* kNameRow = "gem-name";
constexpr const char* kPlaceRow = "gem-place-"; // and the place (0..kPlaces - 1)
constexpr const char* kClearRow = "gem-clear";
// The list's tabs: All, then each of the game's categories.
constexpr const char* kAllTab = "gem-tab-all";
constexpr const char* kCategoryTab = "gem-tab-"; // and the category (gemtext::CategoryOf)
// The list's rows.
constexpr const char* kEmptyCard = "gem-empty";
constexpr const char* kGemCard = "gem-"; // and the gem's id

// The places a set offers: the game's own units hold three gems (Capcom's presets two).
constexpr int kPlaces = gems::kUnitGems;

// What the editor is on: whose sets (a roster id), which one, the place the list is for and the list's tab (a category;
// none for All).
struct Editing {
	int fighter = 0;
	int set = 0;
	int place = 0;
	std::optional<int> category;
	bool operator==(const Editing&) const = default;
};

// The gem in place `place` of `set`; kNoGem for an empty place.
std::uint16_t GemAt(const GemSet& set, int place);
// `set` with `id` in place `place` (kNoGem empties it), packed.
GemSet WithGem(GemSet set, int place, std::uint16_t id);

// Why `id` cannot go in place `place` of `set` (the game's rules, gems::Check); none when it can. Words for the row.
std::optional<std::string> Refusal(const GemSet& set, int place, std::uint16_t id);

std::vector<MenuEntry> SetRows(const GemSet& set, const gemtext::Words& words, bool editable);
// A gem as the list shows it, in the list's order (by category, then id): its words do not change while the game runs,
// so the screen builds the list once (Listed) and each frame only asks which gems the set refuses (ListRows).
struct ListedGem {
	std::uint16_t id = gems::kNoGem;
	int category = 0;
	std::string name;
	// What the row says beside the name: what sets the gem off, and where another gem has the same name and condition,
	// what it does, for how long and what it costs, until the two read apart ("Connect with 10 normal moves. · Damage
	// output +10% · 20 sec.").
	std::string tells;
	std::string group; // the category's name
};
std::vector<ListedGem> Listed(const gemtext::Words& words);
// Empty, then the listed gems of the editor's tab.
std::vector<MenuEntry> ListRows(const Editing& editing, const GemSet& set, const std::vector<ListedGem>& listed, bool editable);
// The list's tabs (GameMenu::tabs): All, then each category by the game's word; and the one the editor is on.
std::vector<std::pair<std::string, std::string>> ListTabs(const gemtext::Words& words);
int TabOf(const Editing& editing);
// The sets page's row of a place, and the place of a row (none for any other row).
std::string PlaceRowOf(int place);
std::optional<int> PlaceOfRow(std::string_view id);
// The list's row of a gem (kEmptyCard for kNoGem), and the gem of a list row (none for Empty and any other id).
std::string CardOf(std::uint16_t id);
std::optional<std::uint16_t> GemOfCard(std::string_view card);

// The first empty place of a set; kPlaces for a full one.
int Filled(const GemSet& set);

// What an action on the editor's pages did: the set to store (as `editing.set` of `editing.fighter`) and a line for the
// status bar.
struct Outcome {
	std::optional<GemSet> store;
	std::string notice;
};
// The sets page for own set `set` (0..4) of `fighter`, on Gem 1.
void Open(MenuNavigation& nav, Editing& editing, int fighter, int set);
// An action on page `screen` (kSetsPage or kListPage), `set` the set being edited as stored. A tab's Shortcut on the list
// moves it to that tab.
Outcome Answer(const MenuAction& action, const std::string& screen, MenuNavigation& nav, Editing& editing, const GemSet& set,
	bool editable);

} // namespace sfxte::gempages
