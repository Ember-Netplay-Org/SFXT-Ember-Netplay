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
# Replay video (ReplayVideo.hxx): the game's capture and link to the encoder
# (platform/FrameGrab, platform/VideoLink), MP4 concatenation through Media
# Foundation, and the launcher's --encode-video encoder link
# (platform/VideoLinkServe, linked from ember_neutral by the launcher's
# dispatch). Media Foundation is delay-loaded so the sidecar loads on systems
# without it; every target linking sfxt_ember sees the capture live.
add_library(sfxt_replay_video STATIC
    "${SFXT_EMBER_DIR}/ReplayAudio.cxx" "${SFXT_EMBER_DIR}/ReplayAudio.hxx" "${SFXT_EMBER_DIR}/ReplayPcm.hxx"
    "${SFXT_EMBER_DIR}/ReplayVideo.cxx" "${SFXT_EMBER_DIR}/ReplayVideo.hxx"
    "${SFXT_EMBER_DIR}/ReplayVideoCombine.cxx"
    "${SFXT_EMBER_ROOT}/src/platform/FrameGrab.cxx" "${SFXT_EMBER_ROOT}/src/platform/FrameGrab.hxx")
target_include_directories(sfxt_replay_video PUBLIC "${SFXT_ROOT}/src")
target_compile_features(sfxt_replay_video PUBLIC cxx_std_20)
target_link_libraries(sfxt_replay_video PUBLIC ember_neutral sfxt_ember_headers sfxt_game spdlog::spdlog d3d9
    mfplat mfreadwrite mfuuid mmdevapi d3d11 dxgi ole32 delayimp)
target_link_options(sfxt_replay_video INTERFACE "/DELAYLOAD:mfplat.dll" "/DELAYLOAD:mfreadwrite.dll")
set_source_files_properties("${SFXT_EMBER_DIR}/ReplayVideo.cxx" "${SFXT_EMBER_DIR}/ReplayVideoCombine.cxx" "${SFXT_EMBER_DIR}/ReplayAudio.cxx"
    PROPERTIES COMPILE_OPTIONS "/W4;/WX;/permissive-")
target_link_libraries(sfxt_ember PUBLIC sfxt_replay_video)
target_link_libraries(SfxtLauncher PRIVATE sfxt_replay_video)
target_link_options(SfxtLauncher PRIVATE "/DELAYLOAD:MMDevAPI.dll" "/DELAYLOAD:d3d11.dll" "/DELAYLOAD:dxgi.dll")
