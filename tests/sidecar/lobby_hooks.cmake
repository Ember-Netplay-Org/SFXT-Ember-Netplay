# HOOKS: room to lobby by direct calls (LobbyHooks.cxx): SFXT_LOBBY, the host's create, state 2 and launch with its row
# swap, the guest's invite, every fallback to FLOW's walk and give-up, and Flow's Direct stage (no game).
sfxt_add_unit_test(NAME SfxtLobbyHooks LABELS unit
    SOURCES lobby_hooks_test.cxx "${SFXT_ROOT}/src/sfxt/LobbyHooks.cxx" "${SFXT_ROOT}/src/sfxt/LobbyFlow.cxx" STD 17 TIMEOUT 15)
target_include_directories(SfxtLobbyHooksTest PRIVATE "${SFXT_ROOT}/src/sfxt")
