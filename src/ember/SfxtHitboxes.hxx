#pragma once

// Ember's hitbox viewer over SFxT's Training battle, as SFV Ember's SfvHitboxes is over SFV's: both points' boxes and
// those of their projectiles out (each its owner's side), from the same data as the frame meter (game::FighterReader:
// each box command of the script on its frame, placed as the game places it), as the library's overlay
// (ui/HitboxOverlay.hxx) draws them through the battle camera's matrices. The switch is the lab's Hitboxes page (the
// library's training.json); the Training battle (SfxtTrainingBattle) keeps its frame's view and draws it. Attack boxes
// are the overlay's Hit, an attack record of kind 4 (no attack: the hit count skips it) its Proximity, hurtboxes its
// Hurt; throw boxes are not told apart (which attack kind is a throw is not known). Pure.

#include "game/FighterReader.hxx"

#include "training/HitBoxes.hxx"

namespace sfxte {

// The boxes of an update's frame as the overlay takes them; not valid without the camera or with no box out.
sf4e::training::BoxView HitboxesOf(const sfxt::game::FighterFrames& fighters);

} // namespace sfxte
