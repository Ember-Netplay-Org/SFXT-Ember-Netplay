# SC2's pure parts (BUILD_PLAN §3 SC2): the GGPO session layout from a battle plan (I4, I8), the I9 director override on
# a byte buffer, and one machine's I8 line protocol (BattleNet). Header-only under src/sfxt/net, no game or GGPO.
sfxt_add_net_logic_test(SfxtSessionLayout session_layout_test.cxx)
sfxt_add_net_logic_test(SfxtDirectorOverride director_override_test.cxx)
sfxt_add_net_logic_test(SfxtBattleNet battle_net_test.cxx)
# TEARDOWN: the battle's end (net/BattleTeardown.hxx, I8 bdone): one stop frame on every member, then a quiet close.
sfxt_add_net_logic_test(SfxtBattleTeardown battle_teardown_test.cxx)
