#pragma once

// The fighters a const.lua lists: its `charas` table read as text, each entry's `code`, `name` and `costume_num`, in
// the table's order (a fighter's id is its place there: SfxtRoster.hxx). The game's own const.lua is the one read, at
// its start, so a game whose data lists more fighters than this build's roster shows them (roster::Adopt).
//
// Only the Lua that const.lua uses is read, as tools/roster/extract_roster.py reads it: `name = { ... }` tables whose
// entries are `['key'] = value`, `key = value` or bare values, with quoted strings, numbers, true/false/nil and nested
// tables. Anything else (arithmetic, calls) is an error that names its line, and nothing is listed.
//
// No game code and no library.

#include <string>
#include <string_view>
#include <vector>

#include "ember/SfxtRoster.hxx"

namespace sfxte::roster {

struct Listing {
	std::vector<ListedFighter> fighters;
	std::string error; // empty when `charas` was read; else why not ("line 12: ...")
};
// The entries of the first top-level `charas = { ... }` of a const.lua's text (a later assignment, or fighters added
// by code, are not seen: the game would have fighters Ember does not show). An entry without a `code` string or a whole
// `costume_num` is an error; its `name` may be missing (empty then).
Listing ListedFighters(std::string_view constLua);

} // namespace sfxte::roster
