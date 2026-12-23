# The rollback core's game-agnostic half (src/netplay, cmake/sfxt_50_netplay.cmake): rung R1 of
# docs/design/EMBER_ROLLBACK_CORE.md section 7. No game: the session and the synctest run over MockBattle, the testbed
# fighter, which every netplay test links as sfxt_netplay_mock.
add_library(sfxt_netplay_mock STATIC "${CMAKE_CURRENT_LIST_DIR}/MockBattle.cxx")
target_include_directories(sfxt_netplay_mock PUBLIC "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(sfxt_netplay_mock PUBLIC sfxt_netplay)

sfxt_add_unit_test(NAME SfxtNetplaySavePool LABELS unit SOURCES save_pool_test.cxx LIBS sfxt_netplay STD 20 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtNetplayCheckpointLog LABELS unit SOURCES checkpoint_log_test.cxx LIBS sfxt_netplay STD 20
    TIMEOUT 15)
# The inputs a replay records (docs/design/EMBER_REPLAYS.md section 3): final once played and confirmed, never changed after.
sfxt_add_unit_test(NAME SfxtNetplayInputHistory LABELS unit SOURCES input_history_test.cxx LIBS sfxt_netplay doctest::doctest STD 20
    TIMEOUT 15)
# A replay's late side (LateInputs.hxx): GGPO's guesses of a remote player and the frames a rollback goes back to.
sfxt_add_unit_test(NAME SfxtNetplayLateInputs LABELS unit SOURCES late_inputs_test.cxx LIBS sfxt_netplay doctest::doctest STD 20
    TIMEOUT 15)
# Intro and floor skips: a fighter's Start request travels beside the pads, never automatically.
sfxt_add_unit_test(NAME SfxtNetplayIntroSkip LABELS unit SOURCES intro_skip_test.cxx LIBS sfxt_netplay STD 20
    TIMEOUT 15)

# Two-way rift pacing on simulated time (R1 e): no clock, no sockets.
sfxt_add_unit_test(NAME SfxtNetplayFramePacer LABELS unit SOURCES frame_pacer_test.cxx LIBS sfxt_netplay STD 20 TIMEOUT 15)

# Two sessions in one process over an impaired loopback link (R1 b, c, d). One executable; each case is a test of its
# own, named by its argument (rollback_session_test.cxx says what each checks). Run without one, it plays GGPO's synctest.
sfxt_add_unit_test(NAME SfxtNetplayRollbackSession LABELS ggpo SOURCES rollback_session_test.cxx
    LIBS sfxt_netplay_mock ws2_32 winmm STD 20 TIMEOUT 30 LOCKS loopback_udp_ports)
foreach(row IN ITEMS "Delay0;delay0;60" "Delay2;delay2;60" "Desync;desync;40" "CallbackFailures;callbacks;40"
        "Disconnect;disconnect;40" "IntroSkip;intro;40" "Rematch;rematch;40"
        "LetsGo;letsgo;40" "SlowPrompt;slowprompt;40" "StallTap;stalltap;40")
    list(GET row 0 name)
    list(GET row 1 case)
    list(GET row 2 timeout)
    add_test(NAME SfxtNetplayRollbackSession${name} COMMAND SfxtNetplayRollbackSessionTest ${case})
    set_tests_properties(SfxtNetplayRollbackSession${name} PROPERTIES TIMEOUT ${timeout})
    sfxt_test_locks(SfxtNetplayRollbackSession${name} loopback_udp_ports)
    sfxt_test_labels(SfxtNetplayRollbackSession${name} ggpo)
endforeach()

# A third session watching P1's stream beside the pair (docs/design/EMBER_SPECTATE.md, "Tests and lab"); watcher_session_test.cxx says
# what each case checks. Run without one, it plays the watch case.
sfxt_add_unit_test(NAME SfxtNetplayWatcherSession LABELS ggpo SOURCES watcher_session_test.cxx
    LIBS sfxt_netplay_mock ws2_32 winmm STD 20 TIMEOUT 60 LOCKS loopback_udp_ports)
foreach(row IN ITEMS "Drop;drop;60" "Outage;outage;60" "Late;late;40" "Keep;keep;60")
    list(GET row 0 name)
    list(GET row 1 case)
    list(GET row 2 timeout)
    add_test(NAME SfxtNetplayWatcherSession${name} COMMAND SfxtNetplayWatcherSessionTest ${case})
    set_tests_properties(SfxtNetplayWatcherSession${name} PROPERTIES TIMEOUT ${timeout})
    sfxt_test_locks(SfxtNetplayWatcherSession${name} loopback_udp_ports)
    sfxt_test_labels(SfxtNetplayWatcherSession${name} ggpo)
endforeach()

# Four sessions in one process through a full mesh of impaired loopback links: a 2v2 of four humans
# (docs/design/EMBER_2V2.md stage 2; mesh_session_test.cxx says what each case checks).
sfxt_add_unit_test(NAME SfxtNetplayMeshSession LABELS ggpo SOURCES mesh_session_test.cxx
    LIBS sfxt_netplay_mock ws2_32 winmm STD 20 TIMEOUT 30 LOCKS loopback_udp_ports)
foreach(row IN ITEMS "Config;config;20" "Delay0;delay0;90" "Delay2;delay2;90" "Disconnect;disconnect;40" "Stagger;stagger;40"
                     "IdlePeer;idle-peer;30" "WatchTeam;watch-team;45" "DistantSeat;distant;90" "StallTap;stalltap;40"
                     "PairDelay0;pair-delay0;90" "TrioDelay0;trio-delay0;90" "TrioDelay2;trio-delay2;90" "TrioDisconnect;trio-disconnect;40")
    list(GET row 0 name)
    list(GET row 1 case)
    list(GET row 2 timeout)
    add_test(NAME SfxtNetplayMeshSession${name} COMMAND SfxtNetplayMeshSessionTest ${case})
    set_tests_properties(SfxtNetplayMeshSession${name} PROPERTIES TIMEOUT ${timeout})
    sfxt_test_locks(SfxtNetplayMeshSession${name} loopback_udp_ports)
    sfxt_test_labels(SfxtNetplayMeshSession${name} ggpo)
endforeach()
