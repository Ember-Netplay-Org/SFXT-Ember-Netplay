#pragma once

// SFxT's gem editor in Ember's picker (docs/design/EMBER_GEMS.md, "The editor"): the player's own five sets for one
// fighter, built from the game's gem table and described in the game's words. Two pages, opened from a fighter's Gems
// row on the team page (Select):
//
//   sets   Set (Left and Right: My set 1-5), Name (the keyboard), Gem 1-3 (Select: the list for that place),
//          "Copy sets from game save", "Clear this set". The pane shows the set: its pips and each gem's sheet.
//   list   Empty, then every gem the game has, grouped by the game's categories (Attack, Defense, Speed, Vitality, Cross
//          Gauge, Assist), each row the gem's name and what sets it off (two gems share a name and differ there). A gem
//          the set cannot take there (the game's rules, gems::Check) is shown disabled with why. Select puts it in and
//          goes back.
//
// A set is kept packed, as the game keeps a unit: emptying a place moves the gems after it up one.
//
// What the pages show and do is pure (rows from a set, a set changed by an action), for the tests; the screen stores the
// set the answer hands back (SetGemSet) and carries out the copy from the game's save (savegems::CopyFromGameSave).

#include "ember/SfxtGemText.hxx"
#include "ember/SfxtGems.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtSaveGems.hxx"

#include "ui/MenuNavigation.hxx"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sfxte::gempages {

using sf4e::ui::MenuAction;
using sf4e::ui::MenuEntry;
using sf4e::ui::MenuNavigation;

constexpr const char* kSetsPage = "gem-sets";
constexpr const char* kListPage = "gem-list";
// The sets page's rows.
constexpr const char* kSetRow = "gem-set";
constexpr const char* kNameRow = "gem-name";
constexpr const char* kPlaceRow = "gem-place-"; // and the place (0..kPlaces - 1)
constexpr const char* kCopyRow = "gem-copy";
constexpr const char* kClearRow = "gem-clear";
// The list's rows.
constexpr const char* kEmptyCard = "gem-empty";
constexpr const char* kGemCard = "gem-"; // and the gem's id

// The places a set offers: the game's own units hold three gems (Capcom's presets two).
constexpr int kPlaces = gems::kUnitGems;

// What the editor is on: whose sets (a roster id), which one, and the place the list is for.
struct Editing {
	int fighter = 0;
	int set = 0;
	int place = 0;
	bool operator==(const Editing&) const = default;
};

// The gem in place `place` of `set`; kNoGem for an empty place.
std::uint16_t GemAt(const GemSet& set, int place);
// `set` with `id` in place `place` (kNoGem empties it), packed.
GemSet WithGem(GemSet set, int place, std::uint16_t id);

// Why `id` cannot go in place `place` of `set` (the game's rules, gems::Check); none when it can. Words for the row.
std::optional<std::string> Refusal(const GemSet& set, int place, std::uint16_t id);

std::vector<MenuEntry> SetRows(const Editing& editing, const GemSet& set, const gemtext::Words& words, bool editable);
// A gem as the list shows it, in the list's order (by category, then id): its words do not change while the game runs,
// so the screen builds the list once (Listed) and each frame only asks which gems the set refuses (ListRows).
struct ListedGem {
	std::uint16_t id = gems::kNoGem;
	std::string name;
	std::string condition;
	std::string group; // the category's name
};
std::vector<ListedGem> Listed(const gemtext::Words& words);
std::vector<MenuEntry> ListRows(const Editing& editing, const GemSet& set, const std::vector<ListedGem>& listed, bool editable);
// The sets page's row of a place, and the place of a row (none for any other row).
std::string PlaceRowOf(int place);
std::optional<int> PlaceOfRow(std::string_view id);
// The list's row of a gem (kEmptyCard for kNoGem), and the gem of a list row (none for Empty and any other id).
std::string CardOf(std::uint16_t id);
std::optional<std::uint16_t> GemOfCard(std::string_view card);

// What an action on the gem pages did: the set to store (as `editing.set` of `editing.fighter`), whether the player asked
// to copy the game save's sets in, and a line for the status bar.
struct Outcome {
	std::optional<GemSet> store;
	bool copyFromSave = false;
	std::string notice;
};
// The sets page for `fighter`, on the own set `choice` names, else My set 1.
void Open(MenuNavigation& nav, Editing& editing, int fighter, gems::Choice choice);
// An action on page `screen` (kSetsPage or kListPage), `set` the set being edited as stored.
Outcome Answer(const MenuAction& action, const std::string& screen, MenuNavigation& nav, Editing& editing, const GemSet& set,
	bool editable);
// The status line after a copy from the game's save.
std::string CopiedLine(const savegems::Copied& copied);

} // namespace sfxte::gempages
