# Package A3 (docs/design/EMBER_ROLLBACK_CORE.md sections 4.4, 4.7, 5.3 and 5.4): a room's match played under the rollback
# core. The game layer gets the frame end's owner (FrameLimiter, which the sidecar installs with the menu hooks); the
# battle layer the process's stack of battle hooks (BattleStack) and one armed match (NetplayBattle); the library glue the
# library's Battle for SFxT (RoomBattle, which owns both) and the room client's desync check (SfxtVerification); the lab
# what a lab build lends a room's match, owned by NetplayLab (the bot for a netplay side, the saves' watches).
target_sources(sfxt_game PRIVATE "${SFXT_GAME_DIR}/FrameLimiter.cxx")
target_sources(sfxt_battle PRIVATE "${SFXT_BATTLE_DIR}/BattleStack.cxx" "${SFXT_BATTLE_DIR}/FrameTimes.cxx"
    "${SFXT_BATTLE_DIR}/NetplayBattle.cxx")
target_sources(sfxt_ember PRIVATE "${SFXT_EMBER_DIR}/RoomBattle.cxx" "${SFXT_EMBER_DIR}/RoomWatch.cxx" "${SFXT_EMBER_DIR}/SfxtVerification.cxx")
target_link_libraries(sfxt_ember PUBLIC sfxt_battle)
target_sources(sfxt_lab PRIVATE "${SFXT_LAB_DIR}/NetplayLab.cxx" "${SFXT_LAB_DIR}/NetplayBot.cxx" "${SFXT_LAB_DIR}/NetplayRecord.cxx"
    "${SFXT_LAB_DIR}/NetplayCoverage.cxx"
    "${SFXT_LAB_DIR}/PresentProbe.cxx" "${SFXT_LAB_DIR}/PresentLook.cxx" "${SFXT_LAB_DIR}/DevFault.cxx")
