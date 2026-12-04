# The launcher's one owner of the game folder (src/sfxt/GameChoice.hxx), its folder check and words (GameCheck.hxx) and the
# sidecar's start signal (StartSignal.hxx): the folder chosen or named, never a Steam library's.
sfxt_add_unit_test(NAME SfxtGameChoice LABELS unit SOURCES game_choice_test.cxx STD 17 TIMEOUT 15 LIBS nlohmann_json::nlohmann_json)
target_include_directories(SfxtGameChoiceTest PRIVATE "${SFXT_ROOT}/src/sfxt")
