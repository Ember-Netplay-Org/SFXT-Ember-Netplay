# SC3: the battle log (BUILD_PLAN §3 SC3): the Input::Director found on each battle System, the I10 e2e lines and the
# room battle the netplay runs. OnlineBattleLog.cxx is the plain part the unit test links.
target_sources(SfxtSidecar PRIVATE
    "${SFXT_SRC}/OnlineBattle.cxx"
    "${SFXT_SRC}/OnlineBattleLog.cxx")