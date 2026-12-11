# The in-game lab in the sidecar (src/lab/SyncTestLab, docs/design/EMBER_ROLLBACK_INGAME.md): with SFXT_LAB on (a
# developer build: scripts/build.ps1 -Lab, which states SFXT_LAB on every configure) the sidecar links sfxt_lab and,
# when SFXT_SYNCTEST is set, hands every lab battle to the rollback core's lab instead of a room's NetplayBattle (src/sfxt/Sidecar.cxx,
# ChooseBattleOwner). Off by default: nothing a player runs links sfxt_lab.
#
# The developer's switches come with it, and only with it (docs/guides/DEV_SWITCHES.md lists which build has each): the
# dev room (src/ember/DevRoom: SFXT_DEV_*, SFXT_PACE), the developer's Versus and the harness's presses
# (src/sfxt/DevLaunch, PolledFile: SFXT_FORCE_*, SFXT_PRESS, command.txt), the frame grab (src/sfxt/DevGrab: SFXT_GRAB,
# the whole frame as drawn, Ember's shell included), the picker's test folder (SFXT_ART_ROOT) and a test copy's name
# (SFXT_NAME) and the bridge's classes stood in for (src/ember/DevBridge: SFXT_DEV_CLASSES), handed to Ember's host and the room's battle through SidecarLayer and NetplayDevelopment (src/sfxt/Sidecar.cxx).
option(SFXT_LAB "Link the rollback core's in-game lab into the sidecar (developer builds)" OFF)
if(SFXT_LAB)
    target_link_libraries(SfxtSidecar PRIVATE sfxt_lab sfxt_preview_image)
    target_compile_definitions(SfxtSidecar PRIVATE SFXT_WITH_LAB=1)
    target_sources(SfxtSidecar PRIVATE "${SFXT_EMBER_DIR}/DevRoom.cxx" "${SFXT_EMBER_DIR}/DevPublicRoom.cxx" "${SFXT_EMBER_DIR}/DevMesh.cxx" "${SFXT_EMBER_DIR}/DevTraining.cxx" "${SFXT_EMBER_DIR}/DevReplay.cxx" "${SFXT_EMBER_DIR}/DevBridge.cxx" "${SFXT_SRC}/DevLaunch.cxx" "${SFXT_SRC}/PolledFile.cxx"
        "${SFXT_SRC}/DevGrab.cxx")
    # A developer build's launcher sends no problem or desync reports: its games are the lab's (forced desyncs, bots),
    # and the report intake is the players'.
    target_compile_definitions(SfxtLauncher PRIVATE SFXT_WITH_LAB=1)
endif()
