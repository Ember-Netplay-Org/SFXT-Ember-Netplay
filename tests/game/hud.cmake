# The cockpit's life bars across a rollback (src/game/battle/HudUndo): the count each undo is given, and the two hooks
# over a fake exe image. No game.
sfxt_add_unit_test(NAME SfxtGameHudUndo LABELS unit SOURCES hud_undo_test.cxx LIBS sfxt_game STD 20 TIMEOUT 30)
