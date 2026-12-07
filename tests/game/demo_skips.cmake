# The battle flow's demo skips (src/game/battle/DemoSkips): the intro's answer from the frame's decision, and the outro's
# LK held off on frames GGPO plays, over a fake exe image. No game.
sfxt_add_unit_test(NAME SfxtGameDemoSkips LABELS unit SOURCES demo_skips_test.cxx LIBS sfxt_game STD 20 TIMEOUT 30)
