# SC3: the online battle log (BUILD_PLAN §3 SC3): the Input::Director found on each battle System, the I10 e2e lines,
# the native checksums and the SFXT_BOT slots. OnlineBattleLog.cxx is the plain part the unit test links.
target_sources(SfxtSidecar PRIVATE
    "${SFXT_SRC}/OnlineBattle.cxx"
    "${SFXT_SRC}/OnlineBattleLog.cxx")