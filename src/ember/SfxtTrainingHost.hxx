#pragma once

// Ember's Training lab over SFxT's Training battle, on the overlay's side, as SFV Ember's SfvTrainingHost: the library's
// lab controls (F6, or the pad's View held with Start), its HUD (the frame meter as the player set it, the recording
// strip, the input displays, the strip of keys; F5 hides it), F7 Record and F8 Play, all over SfxtTrainingLab. The pages
// are the library's, offered by SFxT's Capabilities::trainingFeatures: recording, input history, frame data and the
// meter's options, the HUD, the dummy's reply. SFxT's own pause menu keeps the game's dummy settings, its one recording
// slot and its position reset. Game thread (the overlay draws there), inside ImGui's frame.

#include "common/TrainingPad.hxx"
#include "ui/TrainingInRoom.hxx"

namespace sfxte {

// The lab's settings folder and what SFxT's lab offers. Once, at the start.
void InstallTrainingHost();

// Each frame: the lab's keys, controls and HUD over the Training battle (available), under neither Ember's menu nor the
// game's pause menu; outside the battle the controls close. `room`: where the member stands while the battle is a room's
// Training (empty otherwise), which gives the controls' Back to room row and the HUD's F10 hint.
void DrawTrainingLab(bool available, bool shellShown, bool paused, bool focused, bool called, const sf4e::ui::TrainingRoomStatus& room);

// The lab's controls: while open they hold the pads as Ember's menu does.
bool TrainingControlsOpen();

// Each pad update in Training: the chord that opens the controls (View held, then Start), or on standby starts the
// recording. `physical`: the menu pad's buttons (input::xinput::Physical). True when the game must not see this update's
// buttons (the controls are open, or the chord's Start, which would open its pause menu).
bool TrainingTakesPad(unsigned physical, bool focused);

// The window lost or gained the focus: losing it closes the controls.
void TrainingFocus(bool focused);

} // namespace sfxte
