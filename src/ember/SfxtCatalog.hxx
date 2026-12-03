#pragma once

// SFxT's catalog for Ember's shared code (common/GameCatalog.hxx's Catalog(), defined in SfxtCatalog.cxx): the 55
// fighters of the roster (SfxtRoster.hxx), the team carried in the one shared pick (SfxtPick.hxx: the partner is the
// pick's `ultra`, so the Ultra choices are the fighters), the Versus stages each with its floors, and the table rules the
// game's Versus can play (docs/design/EMBER_VERSUS_RE.md: 1, 3, 5 or 7 rounds of 30, 60 or 99 seconds). No editions,
// no rematch in place, no Random stage, and every copy of the same game data has every stage. Constant: nothing is read
// from the game at run time. Below, the stage choices' words and order for SFxT's own screens.

#include <cstdint>
#include <string>
#include <vector>

namespace sfxte::catalog {

// Every Versus stage and floor as a stage choice (roster::StageChoice), in const.lua's order: what the stage row steps
// through. The first is the default.
const std::vector<std::int64_t>& VersusStageChoices();
// "Mishima Estate", or "Mishima Estate, floor 2" for a stage with more than one; empty for a choice Versus lacks.
std::string StageName(std::int64_t choice);

} // namespace sfxte::catalog
