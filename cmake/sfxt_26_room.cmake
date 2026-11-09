# ROOM: the room's model, its lines, one machine's side over them and the room screen's view of it (src/sfxt/room,
# PIVOT_SF4_STYLE "ROOM"). Pure; in the sidecar for the START package to run, and in the lab, which plays rooms on it.
# With Ember's tests on, CMakeLists.txt defines the lab here; otherwise tests/ui/ui.cmake does, with these sources.
set(SFXT_ROOM_SOURCES "${SFXT_SRC}/room/RoomModel.cxx" "${SFXT_SRC}/room/RoomProtocol.cxx" "${SFXT_SRC}/room/RoomClient.cxx"
    "${SFXT_SRC}/room/RoomPresenter.cxx")
target_sources(SfxtSidecar PRIVATE ${SFXT_ROOM_SOURCES})
if(TARGET SfxtUiLab)
    target_sources(SfxtUiLab PRIVATE ${SFXT_ROOM_SOURCES})
endif()
