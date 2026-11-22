# B163: which files in the game folder are Ember's left-overs the launcher moves away (src/sfxt/LeftOvers.hxx).
sfxt_add_unit_test(NAME SfxtLeftOvers LABELS unit SOURCES left_overs_test.cxx STD 17 TIMEOUT 15)
target_include_directories(SfxtLeftOversTest PRIVATE "${SFXT_ROOT}/src/sfxt")
