
# SC3: the online battle log's lines and director tracker (plain code, no game).
sfxt_add_unit_test(NAME SfxtOnlineBattleLog LABELS unit
    SOURCES online_battle_test.cxx "${SFXT_ROOT}/src/sfxt/OnlineBattleLog.cxx" STD 17 TIMEOUT 15)
target_include_directories(SfxtOnlineBattleLogTest PRIVATE "${SFXT_ROOT}/src/sfxt")
