# Ember's GGPO tests, built from Ember's sources against the GGPO SFxT links (the same overlay port): a cheap guard that
# the fork behaves as Ember's (TEST_PLAN §2). Ember's own registration lives behind its BUILD_TESTING, which SFxT keeps
# off, so they are registered here under SfxtGgpo* names with Ember's arguments, timeouts and pass markers.
set(SFXT_EMBER_TESTS "${CMAKE_SOURCE_DIR}/src/tests")

# Rollback correctness under zero and unequal delays. The arguments are P1 delay, P2 delay, one-way ms, jitter ms, drop
# every N, frames, input hold frames and the corrupt-restore control (Ember's cmake/sf4e_test_targets.cmake).
sfxt_add_unit_test(NAME SfxtGgpoDelayRollback LABELS ggpo SOURCES "${SFXT_EMBER_TESTS}/ggpo_delay_rollback_test.cxx"
    LIBS ggpo::GGPO ws2_32 winmm STD 17 TIMEOUT 50 LOCKS loopback_udp_ports)
foreach(row IN ITEMS "ZeroZero;0 0 20 0 0 300 8" "ZeroOne;0 1 40 30 17 300 1" "FiveZero;5 0 40 30 17 300 1"
        "CorruptRestore;0 0 25 0 0 180 8 1")
    list(GET row 0 name)
    list(GET row 1 args)
    separate_arguments(args)
    add_test(NAME SfxtGgpoDelayRollback${name} COMMAND SfxtGgpoDelayRollbackTest ${args})
    set_tests_properties(SfxtGgpoDelayRollback${name} PROPERTIES TIMEOUT 50)
    sf4e_test_locks(SfxtGgpoDelayRollback${name} loopback_udp_ports)
    sfxt_test_labels(SfxtGgpoDelayRollback${name} ggpo)
endforeach()

# The regression tests of the patched fork: one executable each, run without arguments.
foreach(row IN ITEMS "UdpValidation;udp_validation;15" "ConfirmedFrame;confirmed_frame;15"
        "PendingOutput;pending_output;15" "InputGap;input_gap;15" "DisconnectBeforeInput;disconnect_before_input;15"
        "OutageTolerance;outage_tolerance;45" "SyncRetry;sync_retry;45" "SpectatorBacklog;spectator_backlog;30"
        "SpectatorCapacity;spectator_capacity;15" "SpectatorHandleControl;spectator_handle_control;15")
    list(GET row 0 name)
    list(GET row 1 file)
    list(GET row 2 timeout)
    sfxt_add_unit_test(NAME SfxtGgpo${name} LABELS ggpo SOURCES "${SFXT_EMBER_TESTS}/ggpo_${file}_test.cxx"
        LIBS ggpo::GGPO ws2_32 TIMEOUT ${timeout} LOCKS loopback_udp_ports)
endforeach()
# Ember checks these three by their closing line rather than only the exit code.
set_tests_properties(SfxtGgpoSpectatorBacklog PROPERTIES PASS_REGULAR_EXPRESSION "GGPO spectator backlog passed")
set_tests_properties(SfxtGgpoSpectatorCapacity PROPERTIES PASS_REGULAR_EXPRESSION "GGPO spectator capacity passed")
set_tests_properties(SfxtGgpoSpectatorHandleControl PROPERTIES
    PASS_REGULAR_EXPRESSION "GGPO spectator handle control passed")
# The bounds check GGPO's input bit decoder runs first (the overlay port's input-bits.h, header-only); no sockets.
sfxt_add_unit_test(NAME SfxtGgpoInputBits LABELS ggpo SOURCES "${SFXT_EMBER_TESTS}/ggpo_input_bits_test.cxx" TIMEOUT 15)
