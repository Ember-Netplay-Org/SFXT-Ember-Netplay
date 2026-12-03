# M3 W3 (docs/design/EMBER_MATCH_FLOW.md): a Versus battle from data with no game menu, and the way out of it. The
# game-facing half joins sfxt_game under its rule (Windows and Detours only): the typed launch and the Request it builds
# (VersusLaunch), the menus' state and the calls that move them (MenuFlow), and the game layer's log sink. The sidecar
# adds its developer front end (DevLaunch: SFXT_FORCE_* as a launch) and the harness's polled files; the library glue
# adds the room's match as a launch (RoomLaunch), the battle side of the adapter (SfxtBattle) and the developer's local
# battle (LocalMatch, SFXT_LOCAL_MATCH=1).
target_sources(sfxt_game PRIVATE "${SFXT_GAME_DIR}/GameLog.cxx" "${SFXT_GAME_DIR}/MenuFlow.cxx" "${SFXT_GAME_DIR}/VersusLaunch.cxx")
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/DevLaunch.cxx" "${SFXT_SRC}/PolledFile.cxx")
target_sources(sfxt_ember PRIVATE "${SFXT_EMBER_DIR}/LocalMatch.cxx" "${SFXT_EMBER_DIR}/RoomLaunch.cxx" "${SFXT_EMBER_DIR}/SfxtBattle.cxx")
# EmberHost hooks the game's ExitProcess (its Quit leaves the room first).
target_include_directories(sfxt_ember PRIVATE "${DETOURS_INCLUDE_DIR}")
