# The custom fighters' data hash (src/sfxt/CustomFighterData.hxx, docs/design/EMBER_CUSTOM_FIGHTERS.md): which files of a
# fighter's folders count, and how, on game folders the test makes in the temp folder. Links the real
# CustomFighterData.cxx: folders and files only, no game.
sfxt_add_unit_test(NAME SfxtCustomFighterData LABELS unit
    SOURCES custom_fighter_data_test.cxx "${SFXT_ROOT}/src/sfxt/CustomFighterData.cxx"
    STD 17 TIMEOUT 15)
target_include_directories(SfxtCustomFighterDataTest PRIVATE "${SFXT_ROOT}/src/sfxt")
