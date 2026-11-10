# 2V2: the room decides the Endless lobby's pairing (BUILD_PLAN §3 2V2). LobbyPairing.cxx is the plain part (the rules,
# unit-tested); LobbyCalls.cxx makes its game calls and OnlineLobby.cxx wires it into the lobby's main task.
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/LobbyPairing.cxx")
