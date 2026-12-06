# M3 W3 (docs/design/EMBER_MATCH_FLOW.md): a Versus battle from data with no game menu, and the way out of it. The
# game-facing half joins sfxt_game under its rule (Windows and Detours only): the typed launch and the Request it builds
# (VersusLaunch), the menus' state and the calls that move them (MenuFlow), and the game layer's log sink. The sidecar
# adds its developer front end in a lab build (DevLaunch: SFXT_FORCE_* as a launch, the harness's polled files:
# cmake/sfxt_80_lab_sidecar.cmake); the library glue adds the room's match as a launch (RoomLaunch), which the battle side
# of the adapter plays (RoomBattle, sfxt_76).
target_sources(sfxt_game PRIVATE "${SFXT_GAME_DIR}/GameLog.cxx" "${SFXT_GAME_DIR}/MenuFlow.cxx" "${SFXT_GAME_DIR}/RequestFill.cxx"
    "${SFXT_GAME_DIR}/VersusLaunch.cxx" "${SFXT_GAME_DIR}/VersusRematch.cxx")
target_sources(sfxt_ember PRIVATE "${SFXT_EMBER_DIR}/RoomLaunch.cxx")
# EmberHost hooks the game's ExitProcess (its Quit leaves the room first).
target_include_directories(sfxt_ember PRIVATE "${DETOURS_INCLUDE_DIR}")
