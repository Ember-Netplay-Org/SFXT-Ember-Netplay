# ROOM: the room's model, its lines and one machine's side over them (src/sfxt/room, PIVOT_SF4_STYLE "ROOM", BUILD_PLAN
# I12), from fix/ROOM. EMBER-UI: SF4 Ember's Online Play shell over it (src/sfxt/ui/EmberOnline, the glue; the shell is
# Ember's sf4e_ui) and the room's link to the sidecar (src/sfxt/RoomLink). In the sidecar, and in the lab, which plays
# rooms on it. With Ember's tests on, CMakeLists.txt defines the lab; otherwise tests/ui/ui.cmake does, with these.
set(SFXT_ROOM_SOURCES "${SFXT_SRC}/room/RoomModel.cxx" "${SFXT_SRC}/room/RoomProtocol.cxx" "${SFXT_SRC}/room/RoomClient.cxx"
    "${SFXT_SRC}/room/RoomBattle.cxx")
set(SFXT_EMBER_UI_SOURCES ${SFXT_ROOM_SOURCES} "${SFXT_SRC}/ui/EmberOnline.cxx")
target_sources(SfxtSidecar PRIVATE ${SFXT_EMBER_UI_SOURCES} "${SFXT_SRC}/RoomLink.cxx")
if(TARGET SfxtUiLab)
    target_sources(SfxtUiLab PRIVATE ${SFXT_EMBER_UI_SOURCES})
endif()
# Ember's overlay reads an XInput pad's other menu buttons (RoomOverlay.cxx FeedPad: LB/RB tabs, X, Y, View).
target_link_libraries(SfxtSidecar PRIVATE xinput)
