# The present parameters Ember gives the game's device (src/game/DisplayPolicy.hxx): Borderless on and off, the game's
# full-screen and windowed requests, the refresh rate, the vertical sync rule at every device, and the display mode
# Borderless holds with the player's own saved setting. Pure: no game.
sfxt_add_unit_test(NAME SfxtGameDisplayPolicy LABELS unit SOURCES display_policy_test.cxx doctest_main.cxx
    LIBS sfxt_game doctest::doctest STD 20 TIMEOUT 15)
# The display mode's two hooks (src/game/DisplayMode.hxx) over fake app functions in synthetic executable memory.
sfxt_add_unit_test(NAME SfxtGameDisplayMode LABELS unit SOURCES display_mode_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
