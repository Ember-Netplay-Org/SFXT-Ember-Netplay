# HOOKS: room to lobby by direct game calls (BUILD_PLAN §3 HOOKS). LobbyHooks.cxx is the plain part (the rules, unit-tested);
# LobbyCalls.cxx makes the game calls for it (OnlineLobby.cxx wires both in beside FLOW's walk, SFXT_LOBBY).
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/LobbyHooks.cxx" "${SFXT_SRC}/LobbyCalls.cxx")
