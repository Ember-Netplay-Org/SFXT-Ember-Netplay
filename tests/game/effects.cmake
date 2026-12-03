# The battle's effect state under rollback (src/game/battle, in sfxt_game since package C5): fake Eva pools laid out as
# the game's against a full-copy oracle, the reclaim policy and the actor classifier, the effect addresses as the
# address table gives them. Pure code: no game.
sfxt_add_unit_test(NAME SfxtEffectState LABELS unit
    SOURCES effect_state_tests.cxx effect_state_random_tests.cxx vfx_reclaim_tests.cxx presentation_actors_tests.cxx
        doctest_main.cxx
    LIBS sfxt_game doctest::doctest STD 20 TIMEOUT 60)
