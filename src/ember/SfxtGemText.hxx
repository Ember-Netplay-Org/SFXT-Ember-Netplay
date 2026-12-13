#pragma once

// A gem in the game's own words (docs/design/EMBER_GEMS.md "Text"): its name, type, slot cost, what sets it off, what it
// does and for how long, and an assist gem's cost, composed from the gem's record (SfxtGems.hxx) and the game's text
// files (ui/gem_customize gem.m4s, gem_info.m4s, gem_menu.m4s, read by SfxtGameText from the player's game folder). No
// game text is in Ember: a gem whose words the files lack shows its number.
//
//   record field                     text
//   nameKey                          gem.m4s: "Immense Power Lv.1" (Challenge mode's gems have none: "Gem 308")
//   kind, category                   gem_menu.m4s: "Boost Gem" and "Attack", or "Assist Gem"
//   slots                            gem_menu.m4s's "Slots Used"
//   condition {key, count}           gem_info.m4s with [NUMBER] = count: "Connect with 5 normal moves."
//   durationFrames                   gem_info.m4s 1203 with [GEM_TIME] = seconds: "20 sec."
//   effects {key, magnitude, shown}  shown 2: the label and the rate, "Damage output +10%" (magnitude in tenths of a
//                                    percent); flat boosts: damage absorbed, HP or Cross Gauge bars
//   penalty {key, amount, shown}     shown 2: [NUMBER] = the rate; shown 1: the line as worded
//
// The composing is pure (SheetOf over a Words lookup), for the tests; GameWords reads the files once.

#include "ember/SfxtGems.hxx"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sfxte::gemtext {

// The game's text by key ("ID_GMC_NAM_0022"); none for a key the files lack.
using Words = std::function<std::optional<std::string>(std::string_view key)>;

// One line of what a gem does, and whether it lowers what it names (an arrow down beside it) rather than raising it.
struct GemLine {
	std::string text;
	bool lowers = false;
	bool operator==(const GemLine&) const = default;
};

struct GemSheet {
	std::string name;      // "Immense Power Lv.1"
	std::string kind;      // "Boost Gem · Attack", "Assist Gem"
	std::string slots;     // "Slots Used 1"
	std::string condition; // "Connect with 5 normal moves."
	std::vector<GemLine> effects;
	std::string duration;  // "20 sec."; empty for a gem that acts at once
	std::string penalty;   // an assist gem's cost; empty for none
};

GemSheet SheetOf(const gems::GemRecord& gem, const Words& words);

// What the gem pages and lines put between two parts of a label: " · ".
constexpr const char* kSeparator = " \xC2\xB7 ";

// A gem's category as the game's icons and lists group gems: a boost gem's own (0 Attack .. 4 Cross Gauge), 5 for every
// assist gem.
constexpr int kAssistCategory = 5;
constexpr int kCategories = 6;
int CategoryOf(const gems::GemRecord& gem);
// The game's word for a category (gem_menu.m4s 0404-0408; "Assist Gem" for the assists).
std::string CategoryName(int category, const Words& words);

// The game's words in English from its folder (the patch layer over the resource layer), read at the first use; a
// lookup that finds nothing where the files cannot be read (logged once).
const Words& GameWords();

// A unit's gems in a line: "Immense Power Lv.1, Divine Speed Lv.2"; "No gems" for an empty unit.
std::string UnitLine(const gems::Unit& unit, const Words& words);

} // namespace sfxte::gemtext
