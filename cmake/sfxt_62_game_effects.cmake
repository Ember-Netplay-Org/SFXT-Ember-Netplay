# The battle's effects under rollback (src/game/battle, docs/design/EMBER_EFFECTS_ROLLBACK.md 8 and 9; package C5), in
# sfxt_game under its rule (cmake/sfxt_60_game.cmake): the Eva pool snapshot (EffectState), the sword trails' engine
# (TraceState), the deferred Vfx reclaim (VfxReclaim), the containers' bookkeeping (VfxBookkeeping), the live-only
# presentation actors (PresentationActors.hxx) and BattleEffects, which owns them and their eight hooks; the orphan audit
# (EvaOwners), which the lab reads. Until package C5 they were a library of their own (sfxt_game_effects).
target_sources(sfxt_game PRIVATE
    "${SFXT_GAME_DIR}/battle/EffectState.cxx"
    "${SFXT_GAME_DIR}/battle/TraceState.cxx"
    "${SFXT_GAME_DIR}/battle/VfxReclaim.cxx"
    "${SFXT_GAME_DIR}/battle/VfxBookkeeping.cxx"
    "${SFXT_GAME_DIR}/battle/VfxEffectLinks.cxx"
    "${SFXT_GAME_DIR}/battle/EvaOwners.cxx"
    "${SFXT_GAME_DIR}/battle/BattleEffects.cxx")
