# SFxT's rollback (src/battle, docs/design/EMBER_ROLLBACK_CORE.md section 4.1; package B4): GameBattle, the BattleGame
# seam over the game, and what it keeps beside it (the games played in place, the synctest's and the checkpoints' images and their text). Its only link edges are the
# two layers it sits on, sfxt_game and sfxt_netplay; their usage requirements give it src/ (game/ and netplay/) and the
# library's src/common, and nothing else of the library: an include of ui/, session/ or sf4e/ fails to compile here.
# Later packages (NetplayBattle) add their files with
#   target_sources(sfxt_battle PRIVATE ...)
# from their own cmake/sfxt_<NN>_<name>.cmake (NN above 70).
set(SFXT_BATTLE_DIR "${SFXT_ROOT}/src/battle")
add_library(sfxt_battle STATIC
    "${SFXT_BATTLE_DIR}/GameBattle.cxx"
    "${SFXT_BATTLE_DIR}/NativeReplay.cxx"
    "${SFXT_BATTLE_DIR}/InPlaceGames.cxx"
    "${SFXT_BATTLE_DIR}/BattleImages.cxx"
    "${SFXT_BATTLE_DIR}/CheckpointImages.cxx"
    "${SFXT_BATTLE_DIR}/DumpLines.cxx")
target_link_libraries(sfxt_battle PUBLIC sfxt_game sfxt_netplay)
target_compile_features(sfxt_battle PUBLIC cxx_std_20)
# The library's own bar for its code: a warning fails the build.
target_compile_options(sfxt_battle PRIVATE /W4 /WX /permissive-)
# __FILE__ starts at the checkout, as in the rest of SFxT.
target_compile_options(sfxt_battle PRIVATE "/d1trimfile:${SFXT_SOURCE_ROOT}")
