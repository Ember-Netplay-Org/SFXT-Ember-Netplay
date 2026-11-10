# The room (PIVOT_SF4_STYLE "ROOM"): its model, its lines and one machine's side over them, pure (src/sfxt/room).
#   SfxtRoomModel     unit: members, seats P1..P4, the line and rotations, spectators, picks, rules, start, results
#   SfxtRoomProtocol  unit: every line against tests/data/room-golden.txt, strict reading, other versions refused
#   SfxtRoomClient    unit: a host and guests on an in-memory bridge, hello to match to rotation, leaving, versions
#   SfxtRoomBattle    unit: a room match as the game's online battle (RoomBattle): plan, Ready, result, rotation, cancel
set(SFXT_ROOM_SRC "${SFXT_ROOT}/src/sfxt/room")
function(sfxt_add_room_test name source)
    sfxt_add_unit_test(NAME ${name} LABELS unit SOURCES ${source} ${ARGN} STD 17 TIMEOUT 15)
    target_include_directories(${name}Test PRIVATE "${SFXT_ROOT}/src/sfxt")
endfunction()

sfxt_add_room_test(SfxtRoomModel room_model_test.cxx "${SFXT_ROOM_SRC}/RoomModel.cxx")
sfxt_add_room_test(SfxtRoomProtocol room_protocol_test.cxx "${SFXT_ROOM_SRC}/RoomModel.cxx" "${SFXT_ROOM_SRC}/RoomProtocol.cxx")
sfxt_add_room_test(SfxtRoomClient room_client_test.cxx "${SFXT_ROOM_SRC}/RoomModel.cxx" "${SFXT_ROOM_SRC}/RoomProtocol.cxx"
    "${SFXT_ROOM_SRC}/RoomClient.cxx")
sfxt_add_room_test(SfxtRoomBattle room_battle_test.cxx "${SFXT_ROOM_SRC}/RoomModel.cxx" "${SFXT_ROOM_SRC}/RoomProtocol.cxx"
    "${SFXT_ROOM_SRC}/RoomClient.cxx" "${SFXT_ROOM_SRC}/RoomBattle.cxx")
