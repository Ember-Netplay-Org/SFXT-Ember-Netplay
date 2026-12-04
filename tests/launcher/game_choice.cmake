# The launcher's one owner of the game folder (src/sfxt/GameChoice.hxx): the folder named with --game, else the one
# remembered, never a Steam library's.
sfxt_add_unit_test(NAME SfxtGameChoice LABELS unit SOURCES game_choice_test.cxx STD 17 TIMEOUT 15)
target_include_directories(SfxtGameChoiceTest PRIVATE "${SFXT_ROOT}/src/sfxt")
