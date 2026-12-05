#pragma once

// The gem units a player's choices give their team (docs/design/EMBER_GEMS.md): a standard set or Capcom's preset from
// the tables (SfxtGems.hxx), or one of the player's own sets, built in Ember's gem editor and kept with their pick
// (SfxtPickStore GemSetsOf), and the table's gem rule that says which of them a room match takes. The one place a choice
// becomes ids: the seat's payload (SfxtSaveColours PayloadFor), the pick the room is sent (fitted to the table's rule
// first) and Training all ask here. Beside it, the one way the game's save reaches the sets: the player's "Copy sets
// from game save" (game/GemUnits.hxx). Game thread.

#include "ember/SfxtGems.hxx"
#include "ember/SfxtPick.hxx"

#include <optional>
#include <string>
#include <vector>

namespace sfxte::savegems {

// The unit `choice` gives fighter `fighter` (a roster id) now: a standard set or preset as the tables hold it, one of the
// player's own sets as they built it. None for Choice::None, and for a choice that gives the fighter nothing (a preset
// the console guests lack, an own set that is empty).
std::optional<gems::Unit> UnitFor(gems::Choice choice, int fighter);

// The table's gem rule for the room match this player is in now: the session's table rule; Casual outside a room
// (Training, the lab), where nobody else's rule applies.
gems::Rule TableRule();

// The team with each fighter's choice fitted to `rule`: one the rule allows and that gives the fighter a unit
// (UnitFor), else None. What the room is sent, so a member's pick never fails the table's check for a choice it cannot
// play.
picks::SfxtTeam FittedToRule(const picks::SfxtTeam& team, gems::Rule rule);
// The team as this player's room match takes it: fitted to the table's rule now (TableRule).
picks::SfxtTeam RoomTeam(const picks::SfxtTeam& team);

// The units the team's choices give (UnitFor; an empty unit where it gives none).
gems::TeamUnits UnitsOf(const picks::SfxtTeam& team);

// A set a fighter's Gems row offers, by name: "No gems", "Standard 2", "Capcom set 1", "My set 3 · Rushdown".
struct Option {
	gems::Choice choice;
	std::string name;
};
// The sets fighter `fighter` may carry under `rule`, in the choices' order: No gems, then each choice the rule allows that
// gives the fighter a set (UnitFor).
std::vector<Option> OptionsFor(int fighter, gems::Rule rule);
// An own set's label: "My set 3" (set 2).
std::string OwnSetLabel(int set);
// An own set's name as the editor and the rows show it: "My set 3 · Rushdown", "My set 3".
std::string OwnSetName(int fighter, int set);
// What `rule` lets a fighter carry, in a sentence for the Gems row.
const char* RuleLine(gems::Rule rule);

// The player's "Copy sets from game save": each unit the loaded save holds for any fighter that the game's rules allow
// (gems::Check), with its name, copied into that fighter's own set of the same number where that set is empty. Never
// replaces a set the player built. How many were copied; none when the save could not be read (logged).
struct Copied {
	int sets = 0;
	bool saveRead = false;
};
Copied CopyFromGameSave();

} // namespace sfxte::savegems
