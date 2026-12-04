# Ember's own rollback core for SFxT, its game-facing half (src/game, docs/design/EMBER_ROLLBACK_CORE.md section 4.1): the
# typed address tables, the hooks installed in one transaction, byte patches and the battle driver. It sees Windows and
# Detours only: neither the Ember library's headers (sfxt_ember_headers) nor netplay/ are on its include path, and it
# links neither, so an include of them fails to compile here. Its files include each other by name; what uses it names
# them game/<file>. Later packages add their files from their own cmake/sfxt_<NN>_<name>.cmake (NN above 60) with
#   target_sources(sfxt_game PRIVATE ...)
# and so build under the same rule.
set(SFXT_GAME_DIR "${SFXT_ROOT}/src/game")
add_library(sfxt_game STATIC
    "${SFXT_GAME_DIR}/BattleAddresses.cxx"
    "${SFXT_GAME_DIR}/PortAddresses.cxx"
    "${SFXT_GAME_DIR}/CodePatch.cxx"
    "${SFXT_GAME_DIR}/HookSet.cxx"
    "${SFXT_GAME_DIR}/BattleDriver.cxx" "${SFXT_GAME_DIR}/FramePart.cxx")
target_include_directories(sfxt_game INTERFACE "${SFXT_ROOT}/src" PRIVATE "${DETOURS_INCLUDE_DIR}")
target_compile_features(sfxt_game PUBLIC cxx_std_20)
# The library's own bar for its code: a warning fails the build.
target_compile_options(sfxt_game PRIVATE /W4 /WX /permissive-)
target_link_libraries(sfxt_game PUBLIC ${LIB_DETOURS})
# __FILE__ starts at the checkout, as in the rest of SFxT.
target_compile_options(sfxt_game PRIVATE "/d1trimfile:${SFXT_SOURCE_ROOT}")
