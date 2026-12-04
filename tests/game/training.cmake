# Training (docs/design/EMBER_TRAINING.md): MenuFlow's Training entry, the Training launch's checks and device slots, and
# the follow machine over the Training battle's pause task. No game.
sfxt_add_unit_test(NAME SfxtGameTrainingMode LABELS unit SOURCES training_mode_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
# The frame meter's hitbox timeline read from an action script laid out as the game's interpreter reads it. No game.
sfxt_add_unit_test(NAME SfxtGameFighterReader LABELS unit SOURCES fighter_reader_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
