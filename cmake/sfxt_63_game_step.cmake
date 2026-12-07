# The simulation step of the rollback core (src/game/battle, docs/design/EMBER_ROLLBACK_CORE.md sections 4.5, 4.6 and 5.2;
# package B4), in sfxt_game under its rule (cmake/sfxt_60_game.cmake): SimFrame, the one function every simulated frame
# runs through, PadIo (the local read and the injected pads), BattlePatches (the determinism patches that stay) and
# DemoSkips (the flow's demo skips answered by the frame GGPO plays: the intro's decision, never one machine's LK in the outro).
target_sources(sfxt_game PRIVATE
    "${SFXT_GAME_DIR}/battle/SimFrame.cxx"
    "${SFXT_GAME_DIR}/battle/PadIo.cxx"
    "${SFXT_GAME_DIR}/battle/BattlePatches.cxx"
    "${SFXT_GAME_DIR}/battle/DemoSkips.cxx")
