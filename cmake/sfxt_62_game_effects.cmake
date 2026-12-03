# The battle's effects under rollback (src/game/battle, docs/design/EMBER_EFFECTS_ROLLBACK.md 8 and 9; package C5), in
# sfxt_game under its rule (cmake/sfxt_60_game.cmake): the Eva pool snapshot (EffectState), the deferred Vfx reclaim
# (VfxReclaim), the live-only decor policy (PresentationActors.hxx) and BattleEffects, which owns them and their five
# hooks. Until package C5 they were a library of their own (sfxt_game_effects).
target_sources(sfxt_game PRIVATE
    "${SFXT_GAME_DIR}/battle/EffectState.cxx"
    "${SFXT_GAME_DIR}/battle/VfxReclaim.cxx"
    "${SFXT_GAME_DIR}/battle/VfxSlots.cxx"
    "${SFXT_GAME_DIR}/battle/BattleEffects.cxx")
