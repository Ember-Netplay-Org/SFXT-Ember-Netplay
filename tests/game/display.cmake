# The present parameters Ember gives the game's device (src/game/DisplayPolicy.hxx): Borderless on and off, the game's
# full-screen and windowed requests, the refresh rate, and the vertical sync rule at every device. Pure: no game.
sfxt_add_unit_test(NAME SfxtGameDisplayPolicy LABELS unit SOURCES display_policy_test.cxx doctest_main.cxx
    LIBS sfxt_game doctest::doctest STD 20 TIMEOUT 15)
