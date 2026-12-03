# The battle's effect state under rollback (sfxt_game_effects, cmake/sfxt_35_game_effects.cmake): fake Eva pools laid
# out as the game's against a full-copy oracle, the reclaim policy and the actor classifier. Pure code: no game.
sfxt_add_unit_test(NAME SfxtEffectState LABELS unit
    SOURCES effect_state_tests.cxx effect_state_random_tests.cxx vfx_reclaim_tests.cxx presentation_actors_tests.cxx
        doctest_main.cxx
    LIBS sfxt_game_effects doctest::doctest STD 17 TIMEOUT 60)
