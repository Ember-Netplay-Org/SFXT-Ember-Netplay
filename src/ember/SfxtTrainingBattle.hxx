#pragma once

// One Training battle as Ember follows it (docs/design/EMBER_TRAINING.md): the one object that holds everything Ember keeps
// of a battle, from its first update to its last, as SFV Ember's SfvFrameMeter and SfvTrainingLab hold SFV's:
//   - the frame meter: after each update both points are read (game::FighterReader), made the library's meter samples
//     with each attack's phases from its move's hitbox timeline (MeterFeed, SfxtMeterSample), and measured by the
//     library's FrameMeter with the options the lab's Meter page keeps (training.json); its log is the meter's evidence;
//   - the hitbox viewer's boxes of the last update (SfxtHitboxes), while the viewer is on;
//   - the lab's hold on the battle (TrainingLab): its pads, the dummy's control, and the lab's view, which carries the
//     meter's to the HUD (SfxtTrainingHost).
// Which battle runs is game::TrainingFollow's (the battle's pause task): a new generation makes a new object, and the
// battle no longer running (it leaves, still updating) gives the dummy's control back and drops it. Game thread.

namespace sfxte {

// Follows Training battles after each of their updates (game::SetUpdateWatch) and takes their pads for the lab
// (game::SetPadsOwner). Once, at the start.
void InstallTrainingBattle();

// Inside ImGui's frame, behind every window: the hitbox viewer's boxes as the battle's last update left them, if one runs.
void DrawTrainingBoxes();

// The replay uses the same fighter measurements without taking over Training's lab or dummy.
void DrawReplayMeter();

} // namespace sfxte
