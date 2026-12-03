# The rollback core's game-agnostic half (src/netplay, cmake/sfxt_50_netplay.cmake): rung R1 of
# docs/design/EMBER_ROLLBACK_CORE.md section 7. No game: the session and the synctest run over MockBattle, the testbed
# fighter, which every netplay test links as sfxt_netplay_mock.
add_library(sfxt_netplay_mock STATIC "${CMAKE_CURRENT_LIST_DIR}/MockBattle.cxx")
target_include_directories(sfxt_netplay_mock PUBLIC "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(sfxt_netplay_mock PUBLIC sfxt_netplay)

sfxt_add_unit_test(NAME SfxtNetplaySavePool LABELS unit SOURCES save_pool_test.cxx LIBS sfxt_netplay STD 20 TIMEOUT 15)
