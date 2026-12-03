# The battle sounds of the rollback core (src/game/battle, docs/design/EMBER_ROLLBACK_CORE.md sections 4.8 and 5.2), added
# to sfxt_game (cmake/sfxt_60_game.cmake): the sidecar's SidecarSound re-homed as one BattleSound object, over
# SoundStubs.hxx. Under the same rule as the library: Windows and Detours only, no netplay/.
target_sources(sfxt_game PRIVATE
    "${SFXT_GAME_DIR}/battle/BattleSound.cxx"
    "${SFXT_GAME_DIR}/battle/BattleSoundAudit.cxx"
    "${SFXT_GAME_DIR}/battle/BattleSoundGame.cxx"
    "${SFXT_GAME_DIR}/battle/SoundExtraAddresses.cxx")
