# The rollback core's synctest (src/netplay/SyncTester, docs/design/EMBER_ROLLBACK_CORE.md section 4.10): game-agnostic, so
# it joins sfxt_netplay and builds under that library's rules. Its test is registered by tests/netplay/synctest.cmake.
target_sources(sfxt_netplay PRIVATE "${SFXT_NETPLAY_DIR}/SyncTester.cxx")
