#pragma once

// A developer's switches for Training with no hands on the copy (docs/guides/DEV_SWITCHES.md, docs/design/EMBER_TRAINING.md):
//   SFXT_DEV_TRAINING=home[,<seconds>]   Home's Training row, Training select's Start; Ember leaves the battle that long
//                                        after it runs
//   SFXT_DEV_TRAINING_DUMMY=<action>     every launch's dummy starts so (stand, crouch, jump, cpu, record, playback)
//   SFXT_DEV_LAB=<recording>[,<seconds>][,p1]  the lab plays that named recording on the dummy (p1: as Player 1), looping
//   SFXT_DEV_HITBOXES=1                  the hitbox viewer on for this process
// (SFXT_DEV_TRAINING=room, a room's Wait in Training, is the dev room's: DevRoom.hxx.) Every step logs a "dev training:"
// or "dev lab:" line. Game thread (Ember's tick).

namespace sfxte {

// Once per Ember tick, from the dev room's tick.
void TickDevTrainingSwitches();

} // namespace sfxte
