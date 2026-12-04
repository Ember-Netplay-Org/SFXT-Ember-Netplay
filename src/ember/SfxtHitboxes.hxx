#pragma once

// Ember's hitbox viewer over SFxT's Training battle, as SFV Ember's SfvHitboxes is over SFV's: both points' boxes and
// those of their projectiles out, from the same data as the frame meter (game::FighterReader: each box command of the
// script on its frame, placed as the game places it), drawn with the library's overlay (ui/HitboxOverlay.hxx) through
// the battle camera's matrices. The switch is the lab's Hitboxes page (the library's training.json). Attack boxes are
// the overlay's Hit, an attack record of kind 4 (no attack: the hit count skips it) its Proximity, hurtboxes its Hurt;
// throw boxes are not told apart (which attack kind is a throw is not known). Game thread.

#include "game/FighterReader.hxx"

namespace sfxte {

// After each update of the followed Training battle: the boxes of its frame.
void ReadHitboxes(const sfxt::game::FighterFrames& fighters);
// The battle is gone: nothing is drawn until the next one's first update.
void ForgetHitboxes();
// Inside ImGui's frame, behind every window: the boxes as the last update left them.
void DrawHitboxes();

} // namespace sfxte
