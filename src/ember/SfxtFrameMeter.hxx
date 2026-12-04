#pragma once

// Ember's frame meter over SFxT's Training battle (docs/design/EMBER_TRAINING.md, "The frame meter"), as SFV Ember's
// SfvFrameMeter is over SFV's: after each update of the Training battle (game::SetUpdateWatch) both points are read
// (game::FighterReader), made the library's meter samples with each attack's phases from its move's hitbox timeline
// (SfxtMeterSample), and the library's FrameMeter measures them with the options the lab's Meter page keeps
// (training.json); the lab (SfxtTrainingLab) takes each update after the meter and publishes the meter's view, which the
// lab's HUD draws (SfxtTrainingHost). Game thread.

namespace sfxte {

// Follows Training battles after each of their updates. Once, at the start.
void InstallFrameMeter();

} // namespace sfxte
