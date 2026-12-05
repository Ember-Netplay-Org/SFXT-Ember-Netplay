# The cockpit's life bars across a rollback (src/game/battle/HudResync): the undo count on a fake cockpit, and the two
# hooks over a fake exe image. No game.
sfxt_add_unit_test(NAME SfxtGameHudResync LABELS unit SOURCES hud_resync_test.cxx LIBS sfxt_game STD 20 TIMEOUT 30)
