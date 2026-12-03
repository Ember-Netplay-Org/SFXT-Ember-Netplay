# The battle sounds of the rollback core (src/game/battle, cmake/sfxt_61_game_sound.cmake): the stub logic FRaccie
# tuned in beta 15 (SoundStubs.hxx, verbatim, with its original tests) and BattleSound over fakes.
sfxt_add_unit_test(NAME SfxtGameSoundStubs LABELS unit SOURCES sound_stubs_test.cxx LIBS sfxt_game STD 17 TIMEOUT 15)
