# 2V2: the room's pairing of the Endless lobby (LobbyPairing.cxx): the `lobby player` line, the game's queue fill as plain
# code, the host's matchup for 1v1 and 2v2, the requeue when the lobby's matchup is not the room's, a 2v2 point's Form
# Team and a partner's Confirm, and the Ready gate (no game). SFXT_BOT_IDLE's battle list (net/BotIdle.hxx).
sfxt_add_unit_test(NAME SfxtLobbyPairing LABELS unit
    SOURCES lobby_pairing_test.cxx "${SFXT_ROOT}/src/sfxt/LobbyPairing.cxx" STD 17 TIMEOUT 15)
target_include_directories(SfxtLobbyPairingTest PRIVATE "${SFXT_ROOT}/src/sfxt")
