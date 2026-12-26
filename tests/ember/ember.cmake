# SFxT's adapter for the Ember library (src/ember): the roster, the gems and the pick codec, and the codec's round
# trips. Pure code; the adapter links the library's neutral set (the top-level CMakeLists.txt).
sfxt_add_unit_test(NAME SfxtPick LABELS unit SOURCES SfxtPickTests.cxx SfxtGemsTests.cxx SfxtRosterLuaTests.cxx doctest_main.cxx
    LIBS sfxt_ember_adapter doctest::doctest STD 20 TIMEOUT 30)
# SFxT Ember's shell side (src/ember): the catalog, the identity, the pick store's format, the player's name, the gem text,
# the game's M4S text tables, the menu backdrop's pictures, the desync report's text (SfxtDesyncReport) and the replays
# folder as the Replays screen lists it (ReplayFolder, with the replay tests' fixtures). It links the
# shell's library (the runtime's own seams with it) and the sidecar's log stand-in (log_stub.cxx), but runs no game.
sfxt_add_unit_test(NAME SfxtShell LABELS unit
    SOURCES SfxtShellTests.cxx SfxtGemTextTests.cxx SfxtGameTextTests.cxx SfxtBackdropTests.cxx SfxtDesyncReportTests.cxx
        SfxtReplaysTests.cxx SfxtSteamTests.cxx doctest_main.cxx
        "${SFXT_TESTS_DIR}/sidecar/log_stub.cxx"
    LIBS sfxt_ember doctest::doctest STD 20 TIMEOUT 30)
# The account service the build names (cmake/sfxt_70_ember_shell.cmake), which the identity test expects.
target_compile_definitions(SfxtShellTest PRIVATE "SFXT_TEST_ACCOUNT_SERVICE=\"${EMBER_ACCOUNT_ORIGIN}\"")
target_include_directories(SfxtShellTest PRIVATE "${SFXT_TESTS_DIR}/battle")
# SFxT's picker walked without a frame (src/ember/SfxtPickPages, SfxtPickStore): the game's board shape under the pad,
# the slots, the swap rule, Random, the team and stage pages, the openings and the pick file with its gem sets; the Gems
# page and the gem editor's pages (SfxtGemChoice, SfxtGemPages); and its picture store on a game folder the test builds, with a fake uploader
# (SfxtPictures).
sfxt_add_unit_test(NAME SfxtPicker LABELS unit
    SOURCES SfxtPickerTests.cxx SfxtGemPagesTests.cxx SfxtGemChoiceTests.cxx SfxtPicturesTests.cxx doctest_main.cxx
        "${SFXT_TESTS_DIR}/sidecar/log_stub.cxx"
    LIBS sfxt_ember doctest::doctest STD 20 TIMEOUT 60)
# The dev room's loopback guard (src/ember/DevLoopback.hxx): its public-room and trust steps act on a service on this PC only;
# its roles (DevRoomRoles.hxx) and its step clock (DevStepTimer.hxx).
sfxt_add_unit_test(NAME SfxtDevRoom LABELS unit SOURCES SfxtDevLoopbackTests.cxx SfxtDevRoomRolesTests.cxx doctest_main.cxx
    LIBS sfxt_ember_adapter doctest::doctest STD 20 TIMEOUT 30)
