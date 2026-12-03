# The synctest (src/netplay/SyncTester): rung R1 (a) of docs/design/EMBER_ROLLBACK_CORE.md section 7, over MockBattle.
sfxt_add_unit_test(NAME SfxtNetplaySyncTester LABELS unit SOURCES sync_tester_test.cxx LIBS sfxt_netplay_mock STD 20 TIMEOUT 60)
