# The state graft (src/game/battle, cmake/sfxt_61_game_battle.cmake) over a synthetic battle: fake vftables, MSVC map
# nodes and memento rings that behave as the engine's (tests/game/FakeBattle.hxx), no game. Rung R2 of
# docs/design/EMBER_ROLLBACK_CORE.md section 7 is the in-game synctest that drives the same code.
sfxt_add_unit_test(NAME SfxtGameMementoStore LABELS unit SOURCES memento_store_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtGameBattleExtras LABELS unit SOURCES battle_extras_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtLabSeedAudit LABELS unit SOURCES seed_audit_test.cxx LIBS sfxt_lab STD 20 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtGameFlowState LABELS unit SOURCES flow_state_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtGameVfxBookkeeping LABELS unit SOURCES vfx_bookkeeping_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtGameVfxEffectLinks LABELS unit SOURCES vfx_effect_links_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtGameTraceState LABELS unit SOURCES trace_state_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
