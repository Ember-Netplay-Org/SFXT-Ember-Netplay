# SFxT's public room host (src/roomhost/SfxtHostCatalog.cxx, docs/design/PUBLIC_ROOMS.md): the rooms it serves and its
# listing, with the game's own catalog (the adapter). The host itself builds on Linux (scripts/build-room-host-linux.sh);
# this compiles its catalog file against the library's room host header.
sfxt_add_unit_test(NAME SfxtRoomHost LABELS unit
    SOURCES SfxtRoomHostTests.cxx "${SFXT_ROOT}/src/roomhost/SfxtHostCatalog.cxx" doctest_main.cxx
    LIBS sfxt_ember_adapter doctest::doctest nlohmann_json::nlohmann_json STD 20 TIMEOUT 30)
target_include_directories(SfxtRoomHostTest PRIVATE "${SFXT_GENERATED}" "${SFXT_EMBER_ROOT}/server/roomhost")
