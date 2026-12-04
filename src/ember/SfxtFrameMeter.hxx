#pragma once

// Ember's frame meter over SFxT's Training battle (docs/design/EMBER_TRAINING.md, "The frame meter"), as SFV Ember's
// SfvFrameMeter is over SFV's: after each update of the Training battle (game::SetUpdateWatch) both points are read
// (game::FighterReader), made the library's meter samples with each attack's phases told by its contact (SfxtMeterSample),
// and the library's FrameMeter measures them; the overlay draws the library's meter window (ui::DrawFrameMeterWindow)
// with the options the library keeps in training.json. Game thread (the overlay draws there too).

namespace sfxte {

// Follows Training battles after each of their updates. Once, at the start.
void InstallFrameMeter();

// The meter over the Training battle, one frame of the overlay (SfxtTrainingHud): F5 hides and shows it. `shown`: the
// HUD may draw now (a Training battle runs, nothing is over it).
void DrawFrameMeter(bool shown);

} // namespace sfxte
