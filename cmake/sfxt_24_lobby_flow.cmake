# FLOW: room to lobby (BUILD_PLAN §3 FLOW). LobbyFlow.cxx is the plain part (the rules, unit-tested); OnlineLobby.cxx
# wires it to the game: the ONLINE BATTLE menu's poll hook, Create, Search and join through the menu's own listener,
# and the lobby line over EmberNet.
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/LobbyFlow.cxx" "${SFXT_SRC}/OnlineLobby.cxx")