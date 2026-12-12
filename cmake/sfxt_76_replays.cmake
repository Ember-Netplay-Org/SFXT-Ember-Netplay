# Replays (docs/design/EMBER_REPLAYS.md): every room match recorded as it is played, and played again. The rollback core
# keeps the inputs each frame was played on until they are final (InputHistory) and plays a file's frames (its replay
# role, RollbackSessionReplay); the battle layer owns the file format
# (ReplayFile, its JSON header ReplayHeader) and the recorder that writes it progressively (ReplayRecorder); the
# library glue writes a room match's file into the data folder (ReplayRecording) and plays a file again (ReplayPlayback),
# both owned by RoomBattle, and the Replays screen's service lists, keeps and imports the folder's files (SfxtReplays,
# ReplayFolder).
target_sources(sfxt_netplay PRIVATE "${SFXT_NETPLAY_DIR}/InputHistory.cxx" "${SFXT_NETPLAY_DIR}/RollbackSessionReplay.cxx")
target_sources(sfxt_battle PRIVATE "${SFXT_BATTLE_DIR}/ReplayFile.cxx" "${SFXT_BATTLE_DIR}/ReplayHeader.cxx"
    "${SFXT_BATTLE_DIR}/ReplayRecorder.cxx")
target_link_libraries(sfxt_battle PRIVATE nlohmann_json::nlohmann_json)
target_sources(sfxt_ember PRIVATE "${SFXT_EMBER_DIR}/ReplayRecording.cxx" "${SFXT_EMBER_DIR}/ReplayPlayback.cxx"
    "${SFXT_EMBER_DIR}/ReplayFolder.cxx" "${SFXT_EMBER_DIR}/SfxtReplays.cxx" "${SFXT_EMBER_DIR}/ReplayLayer.cxx"
    "${SFXT_EMBER_DIR}/ReplayObservation.cxx")
