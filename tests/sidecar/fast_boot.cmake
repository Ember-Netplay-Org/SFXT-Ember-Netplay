# FB: fast boot's rules (FastBoot.cxx): the flow rows, the title press, the countdown patch on a code page, sfxt.env, and
# the title pick over the game-device module's device classes (sfxt_game_devices).
sfxt_add_unit_test(NAME SfxtFastBoot LABELS unit
    SOURCES fast_boot_test.cxx "${SFXT_ROOT}/src/sfxt/FastBoot.cxx"
    LIBS sfxt_game_devices STD 17 TIMEOUT 15)
target_include_directories(SfxtFastBootTest PRIVATE "${SFXT_ROOT}/src/sfxt" "${SFXT_ROOT}/src")
