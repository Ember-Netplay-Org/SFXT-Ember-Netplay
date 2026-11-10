# FLOW: room to lobby's rules (LobbyFlow.cxx): the main menu presses, the NetworkMode row swap, Create, Search and join,
# the lobby line and the stage budgets (no game).
sfxt_add_unit_test(NAME SfxtLobbyFlow LABELS unit
    SOURCES lobby_flow_test.cxx "${SFXT_ROOT}/src/sfxt/LobbyFlow.cxx" STD 17 TIMEOUT 15)
target_include_directories(SfxtLobbyFlowTest PRIVATE "${SFXT_ROOT}/src/sfxt")