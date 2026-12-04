# Every costume in the data offered in the game's menus (CostumeLicences.hxx): the word's rule and the walk over the game's
# map layout, on maps the test builds. Links the real CostumeLicences.cxx (its Apply needs the game, so only the pure
# parts run) with the Log stand-in, and the game layer (sfxt_game: the port's address table, the hook set).
sfxt_add_unit_test(NAME SfxtCostumeLicences LABELS unit
    SOURCES costume_licences_test.cxx log_stub.cxx "${SFXT_ROOT}/src/sfxt/CostumeLicences.cxx"
    LIBS sfxt_game STD 20 TIMEOUT 15)
target_include_directories(SfxtCostumeLicencesTest PRIVATE "${SFXT_ROOT}/src/sfxt" "${SFXT_ROOT}/src" "${DETOURS_INCLUDE_DIR}")
