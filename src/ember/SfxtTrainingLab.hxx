#pragma once

// Ember's Training lab over SFxT's Training battle (docs/design/EMBER_TRAINING.md, "The lab"), as SFV Ember's
// SfvTrainingLab is over SFV's: dummy recording and playback in eight slots and the dummy's reply, the library's model
// (training/TrainingSession.hxx, DummyReply.hxx, LabCore.hxx) on SFxT's battle. The controls and the HUD are the
// library's too, drawn by SfxtTrainingHost.
//
// Where the game is touched, all of it only in the Training battle SfxtTraining follows:
//   - each frame, the director's pad words after the game's last writer (game::TrainingPads): on standby and while
//     recording the player's word plays the dummy and the player stands; a playback or a reply puts the slot's frames in
//     the dummy's words (its point's and its partner's: the tag is the dummy's too), turned for its facing. Otherwise
//     nothing is written and the game's own dummy plays;
//   - while the lab supplies the dummy's input, the dummy's two player records in the battle's live Setting play their
//     pad word with no device (game::kLabControl), from the first frame the lab supplies to the one after the last, then
//     get back what they had (training::DummyControl). A dummy action chosen in the pause menu meanwhile stands, and the
//     lab stops; a reset that puts the game's control back is overwritten again while the lab plays.
// The game's own record and playback (the pause menu's one slot) stay the game's, beside the lab, as SFV Ember leaves
// SFV's. It reads the fighters through the frame meter's follower (SfxtFrameMeter). Game thread.

#include "game/FighterReader.hxx"

#include "training/FrameMeter.hxx"
#include "training/TrainingSession.hxx"

#include <array>

namespace sfxte {

// Becomes the owner of the Training battle's pads (game::SetPadsOwner). Once, at the start.
void InstallTrainingLab();

// The lab as the controls and the HUD read it, and what they send it. Any thread.
sf4e::training::View ReadTrainingLab();
bool SubmitTrainingLab(const sf4e::training::Command& command);

// Each frame: Ember's lab controls are open, which hold the pad (standby and recording wait; a playback goes on).
void SetTrainingLabControlsOpen(bool open);

// Each side's input as the battle took it in this update (the lab's words), for the meter's input lanes.
std::array<unsigned, 2> TrainingLabInputs();
// The followed battle is leaving (it still updates): the lab closes, giving the dummy's control back.
void CloseTrainingLab();
// After each update of the followed Training battle: its System, the fighters as the meter's samples and as read, and
// the meter's view, which the lab publishes with its own.
void TrainingLabAfterUpdate(void* system, const std::array<sf4e::training::FighterSample, 2>& samples,
	const sfxt::game::FighterFrames& fighters, const sf4e::training::MeterView& meter);

} // namespace sfxte
