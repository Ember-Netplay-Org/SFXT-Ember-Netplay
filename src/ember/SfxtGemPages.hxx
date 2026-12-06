#pragma once

// SFxT's gem editor in Ember's picker (docs/design/EMBER_GEMS.md, "The editor"): one of the player's own sets for one
// fighter, built from the game's gem table and described in the game's words. Two pages, opened from the Gems page
// (SfxtGemChoice) on one own set:
//
//   sets   Name (the keyboard), Gem 1-3 (Select: the list for that place), Done (back to the Gems page), "Clear this
//          set". The pane shows the set: its pips and each gem's sheet. Every change is stored as it is made, and the
//          screen says so ("Saved to My set 2.").
//   list   Search (the keyboard; the list follows what is typed), Empty, then the gems the game has, under tabs of the
//          game's categories (All, Attack, Defense, Speed, Vitality, Cross Gauge, Assist; LB and RB), by name and level,
//          each row the gem's name, what it does and what sets it off, and where two gems would still read alike, what
//          tells them apart. A gem the set cannot take there (the game's rules, gems::Check) is shown disabled, and the
//          pane says why. Select puts it in and goes back to the next empty place. Y opens the search.
//
// A set is kept packed, as the game keeps a unit: emptying a place moves the gems after it up, and the place says so.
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
constexpr const char* kDoneRow = "gem-done";
constexpr const char* kClearRow = "gem-clear";
// The list's tabs: All, then each of the game's categories.
constexpr const char* kAllTab = "gem-tab-all";
constexpr const char* kCategoryTab = "gem-tab-"; // and the category (gemtext::CategoryOf)
// The list's rows.
constexpr const char* kSearchRow = "gem-search";
constexpr const char* kEmptyCard = "gem-empty";
constexpr const char* kGemCard = "gem-"; // and the gem's id
// What Y does on the list, for the hint bar: opens the search.
constexpr const char* kSearchHint = "Search";

// The places a set offers: the game's own units hold three gems (Capcom's presets two).
constexpr int kPlaces = gems::kUnitGems;

// What the editor is on: whose sets (a roster id), which one, the place the list is for, the list's tab (a category;
// none for All) and its search as last accepted.
struct Editing {
	int fighter = 0;
	int set = 0;
	int place = 0;
	std::optional<int> category;
	std::string search;
	bool operator==(const Editing&) const = default;
};

// The gem in place `place` of `set`; kNoGem for an empty place.
std::uint16_t GemAt(const GemSet& set, int place);
// `set` with `id` in place `place` (kNoGem empties it), packed.
GemSet WithGem(GemSet set, int place, std::uint16_t id);

// Why `id` cannot go in place `place` of `set` (the game's rules, gems::Check); none when it can. Words for the row.
std::optional<std::string> Refusal(const GemSet& set, int place, std::uint16_t id);

std::vector<MenuEntry> SetRows(const GemSet& set, const gemtext::Words& words, bool editable);
// Whether `action` on the sets page leaves the editor for the Gems page: Back, or Done.
bool Leaves(const MenuAction& action);
// The line after a change is stored: "Saved to My set 2 · Rushdown."
std::string SavedLine(int set, const GemSet& saved);
// How the set's last change went this visit, for the editor's header: nothing changed yet, stored, or refused.
enum class SaveState { Untouched, Saved, Failed };

// A gem as the list shows it, in the list's order (by category, then name and level, then the game's number); the list
// holds the gems the game's Gem Customize offers (gems::InGemMenu), not Challenge mode's. Its words
// do not change while the game runs, so the screen builds the list once (Listed) and each frame only asks which gems the
// set refuses and which the search finds (ListRows).
struct ListedGem {
	std::uint16_t id = gems::kNoGem;
	int category = 0;
	std::string name;
	// What it does and for how long ("Incurred damage cut · 10 sec."), and where another gem has the same name, effect
	// and condition, its cost, then its number, until the two read apart.
	std::string effect;
	std::string condition; // what sets it off
	std::string group;     // the category's name
	std::string folded;    // every word above and an assist gem's cost, in lower case, for the search
};
std::vector<ListedGem> Listed(const gemtext::Words& words);
// The listed gem `id`; null for one the list lacks.
const ListedGem* ListedOf(const std::vector<ListedGem>& listed, std::uint16_t id);
// The search the list follows now: what is being typed while the search is open, else the search accepted.
std::string_view Query(const Editing& editing, const MenuNavigation& nav);
// Whether `gem` answers `query`: each of its words is in the gem's words, in any case.
bool Matches(const ListedGem& gem, std::string_view query);
// Search, Empty, then the listed gems of the editor's tab that answer `query`.
std::vector<MenuEntry> ListRows(const Editing& editing, const GemSet& set, const std::vector<ListedGem>& listed, std::string_view query,
	bool editable);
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

// What an action on the editor's pages did: the set to store (as `editing.set` of `editing.fighter`), a line for the
// status bar, and whether to open the list's search (Y on the list: the screen opens the row's keyboard).
struct Outcome {
	std::optional<GemSet> store;
	std::string notice;
	bool search = false;
};
// The sets page for own set `set` (0..4) of `fighter`, on Gem 1.
void Open(MenuNavigation& nav, Editing& editing, int fighter, int set);
// An action on page `screen` (kSetsPage or kListPage), `set` the set being edited as stored. A tab's Shortcut on the list
// moves it to that tab. Leaving the editor (Leaves) is the Gems page's to answer.
Outcome Answer(const MenuAction& action, const std::string& screen, MenuNavigation& nav, Editing& editing, const GemSet& set,
	bool editable);

} // namespace sfxte::gempages
