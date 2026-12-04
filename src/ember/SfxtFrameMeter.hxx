#pragma once

// Ember's frame meter over SFxT's Training battle (docs/design/EMBER_TRAINING.md, "The frame meter"), as SFV Ember's
// SfvFrameMeter is over SFV's: after each update of the Training battle (game::SetUpdateWatch) both points are read
// (game::FighterReader), each made the library's meter sample (MeterSample), and the library's FrameMeter measures
// them; the overlay draws the library's meter window (ui::DrawFrameMeterWindow) with the options the library keeps in
// training.json. What SFxT gives the meter: each fighter's state (free, walk, dash, guard pose, blockstun, hit, blow,
// down, rise, throw, attack) and its hitstop; not where an attack's boxes are out, so an attack is drawn as one kind of
// cell (the library's Attack, no startup / active / recovery split) and advantage is measured from contact to both
// fighters free again. Game thread (the overlay draws there too).

#include "game/FighterReader.hxx"

#include "training/FrameMeter.hxx"

namespace sfxte {

// The library's sample of a fighter as the reader saw it. Pure.
sf4e::training::FighterSample MeterSample(const sfxt::game::FighterFrame& frame);

// Follows Training battles after each of their updates. Once, at the start.
void InstallFrameMeter();

// The meter over the Training battle, one frame of the overlay (SfxtTrainingHud): F5 hides and shows it. `shown`: the
// HUD may draw now (a Training battle runs, nothing is over it).
void DrawFrameMeter(bool shown);

} // namespace sfxte
