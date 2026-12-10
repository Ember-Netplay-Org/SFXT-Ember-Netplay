# SFxT's rollback seam (src/battle, cmake/sfxt_70_battle.cmake): GameBattle over a fake SFxT battle whose update and pad
# read are hooked functions of a fake exe image (FakeSfxt), so the whole stack runs with no game. The fake builds on the
# game layer's synthetic battle (tests/game) and the two-session link (tests/netplay).
add_library(sfxt_battle_fake STATIC "${CMAKE_CURRENT_LIST_DIR}/FakeSfxt.cxx")
target_include_directories(sfxt_battle_fake PUBLIC "${CMAKE_CURRENT_LIST_DIR}" "${SFXT_TESTS_DIR}/game" "${SFXT_TESTS_DIR}/netplay"
    "${SFXT_TESTS_DIR}/support")
target_link_libraries(sfxt_battle_fake PUBLIC sfxt_battle)

# The order of every save and load step, failures latched, ignored inputs, the confirmed result, and the synctest at
# distances 1..8 (random schedules, mispredictions) over the whole stack, with a forgotten extra caught and named; the
# latest checkpoints' images, bytes and all.
sfxt_add_unit_test(NAME SfxtBattleGameBattle LABELS unit SOURCES game_battle_test.cxx LIBS sfxt_battle_fake STD 20 TIMEOUT 120)

# A part's hashed bytes as dump lines, and several parts' lines kept to a room (a desync report's bytes).
sfxt_add_unit_test(NAME SfxtBattleDumpLines LABELS unit SOURCES dump_lines_test.cxx LIBS sfxt_battle_fake STD 20 TIMEOUT 15)

# Two sessions over GameBattle on two fake battles through an impaired loopback link (real GGPO): every confirmed
# checkpoint equal, the same result on both. One executable: without an argument both machines play at delay 0, with
# "delay2" at delay 2.
sfxt_add_unit_test(NAME SfxtBattleSession LABELS ggpo SOURCES game_battle_session_test.cxx
    LIBS sfxt_battle_fake ws2_32 winmm STD 20 TIMEOUT 90 LOCKS loopback_udp_ports)
add_test(NAME SfxtBattleSessionDelay2 COMMAND SfxtBattleSessionTest delay2)
set_tests_properties(SfxtBattleSessionDelay2 PROPERTIES TIMEOUT 90)
sfxt_test_locks(SfxtBattleSessionDelay2 loopback_udp_ports)
sfxt_test_labels(SfxtBattleSessionDelay2 ggpo)

# NetplayBattle (package A3) over the fake battle: its phases as the room drives them (no peer), a whole match on two
# machines through the impaired link (real GGPO), a state failure that latches and leaves, and a match recorded on P1
# and played again from its replay file with no peer (and cut short, to its cut; and stopped by the player part way).
# Without an argument the phases; "match", "failure" and "replay" the two-machine cases.
sfxt_add_unit_test(NAME SfxtNetplayBattle LABELS ggpo SOURCES netplay_battle_test.cxx
    LIBS sfxt_battle_fake ws2_32 winmm STD 20 TIMEOUT 60 LOCKS loopback_udp_ports)
foreach(case match failure replay)
    set(test SfxtNetplayBattle_${case})
    add_test(NAME ${test} COMMAND SfxtNetplayBattleTest ${case})
    set_tests_properties(${test} PROPERTIES TIMEOUT 120)
    sfxt_test_locks(${test} loopback_udp_ports)
    sfxt_test_labels(${test} ggpo)
endforeach()

# The rematch prompt over a game's WIN: the frame's prompt words (both chose / still asked / over), and when the WIN is
# held for them.
sfxt_add_unit_test(NAME SfxtBattleRematchPrompt LABELS unit SOURCES rematch_prompt_test.cxx
    LIBS sfxt_battle doctest::doctest STD 20 TIMEOUT 15)

# The games a battle plays in place: its result, the Restart and the next game's result as one stream, taken in order once
# confirmed; a load takes back what a later frame decided; one Restart per WIN; the WIN screen.
sfxt_add_unit_test(NAME SfxtBattleInPlaceGames LABELS unit SOURCES in_place_games_test.cxx
    LIBS sfxt_battle doctest::doctest STD 20 TIMEOUT 15)

# FrameTimes: the hitch lines that name a netplay frame's parts.
sfxt_add_unit_test(NAME SfxtBattleFrameTimes LABELS unit SOURCES frame_times_test.cxx LIBS sfxt_battle_fake STD 20 TIMEOUT 15)
