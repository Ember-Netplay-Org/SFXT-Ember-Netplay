# The state graft (src/game/battle, package B2 of docs/design/EMBER_ROLLBACK_CORE.md section 8): the views of the battle's
# objects, the engine's memento rings, the gap list and the flow, built into sfxt_game under its rule (Windows and Detours
# only, no library, no netplay/). Its files include each other and B1's as game/<file>, so the library's own sources see
# src/ as its users do.
set(SFXT_GAME_BATTLE_DIR "${SFXT_ROOT}/src/game/battle")
target_sources(sfxt_game PRIVATE
    "${SFXT_GAME_BATTLE_DIR}/BattleObjects.cxx"
    "${SFXT_GAME_BATTLE_DIR}/MementoStore.cxx"
    "${SFXT_GAME_BATTLE_DIR}/EngineCalls.cxx"
    "${SFXT_GAME_BATTLE_DIR}/BattleExtras.cxx"
    "${SFXT_GAME_BATTLE_DIR}/FlowState.cxx"
    "${SFXT_GAME_BATTLE_DIR}/VfxCensus.cxx")
target_include_directories(sfxt_game PRIVATE "${SFXT_ROOT}/src")
