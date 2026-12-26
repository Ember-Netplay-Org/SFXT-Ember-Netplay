#pragma once

// SFxT's catalog for Ember's shared code (common/GameCatalog.hxx's Catalog(), defined in SfxtCatalog.cxx): the
// fighters of the roster (SfxtRoster.hxx: the built-in 55 and a game's custom fighters), the team carried in the one shared pick (SfxtPick.hxx: the partner is the
// pick's `ultra`, so the Ultra choices are the fighters), every stage with its floors, and the table rules the
// game's Versus can play (docs/design/EMBER_VERSUS_RE.md: 1, 3, 5 or 7 rounds of 30, 60 or 99 seconds). No editions, and
// every copy of the same game data has every stage. Rematch in place is on: the game's own Rematch starts the next game
// in the same Versus battle (docs/design/EMBER_MATCH_FLOW.md "Rematch in place"). Random is a stage choice of its own, which
// P1's Ready resolves to a stage and floor by the runtime's roll; the Training stage is left out of that draw. Constant:
// nothing is read from the game at run time. Below, the stage choices' words and order for SFxT's own screens.

#include <cstdint>
#include <string>
#include <vector>

namespace sfxte::catalog {

// The stage choice that stands for Random (the catalog's randomStage, the library's selection::RandomStageId): a local
// choice only, never valid on the wire.
inline constexpr std::int64_t kRandomStage = 255;

// Every stage choice (roster::StageChoice), in const.lua's order with the Training stage last (as the game's own stage
// board places it), each stage's All floors first and then its fixed floors (a stage with more than one): what the
// stage row steps through. The first is the default, so a fresh or unreadable pick never lands on the Training stage.
const std::vector<std::int64_t>& VersusStageChoices();
// "Mishima Estate" (all floors), or "Mishima Estate, floor 2" for a fixed floor; empty for a choice Versus lacks
// (Random's name is the shared catalog's word, ui::StageLabel).
std::string StageName(std::int64_t choice);

} // namespace sfxte::catalog
