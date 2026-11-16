# SFXT-SHELL: SFxT's own Online play interface on the V2 kit (src/sfxt/ui/shell, ROOM_CONNECT_UX §5), drawn behind
# SFXT_SHELL=sfxt (I11, default sf4) by RoomOverlay.cxx through RoomLink's FrameSfxt. In the sidecar and the lab; the
# SfxtShell test (and the other glue tests) get them through SFXT_EMBER_UI_SOURCES, as SETTINGS' do
# (cmake/sfxt_27_room.cmake sets the list, so this module comes after it).
set(SFXT_SHELL_SOURCES
    "${SFXT_SRC}/ui/shell/BoardView.cxx"
    "${SFXT_SRC}/ui/shell/SfxtShell.cxx"
    "${SFXT_SRC}/ui/shell/CreateScreen.cxx"
    "${SFXT_SRC}/ui/shell/JoinScreen.cxx"
    "${SFXT_SRC}/ui/shell/PublicRoomsScreen.cxx"
    "${SFXT_SRC}/ui/shell/RoomBoardScreen.cxx"
    "${SFXT_SRC}/ui/shell/SettingsScreen.cxx")
list(APPEND SFXT_EMBER_UI_SOURCES ${SFXT_SHELL_SOURCES})
target_sources(SfxtSidecar PRIVATE ${SFXT_SHELL_SOURCES})
if(TARGET SfxtUiLab)
    target_sources(SfxtUiLab PRIVATE ${SFXT_SHELL_SOURCES})
endif()
