# The Python tools' self-tests (tools/), run by the build PC's own Python 3: isolated (-I) and writing no bytecode into
# the source tree (-B). A Python command is not an executable target, so a cross build's CMAKE_CROSSCOMPILING_EMULATOR
# (Wine) is not put before it: the tests run natively. Without Python 3 they are not registered.
#
# tools/coverage/check_coverage.py compares the state coverage table (tools/coverage/state_coverage.json) with the source:
# it fails when a save or a mask changes and the table was not rebuilt (docs/design/EMBER_STATE_COVERAGE.md,
# "Re-running"), or when a MISSING range has no reviewed verdict (tools/coverage/reviewed.py).
find_package(Python3 COMPONENTS Interpreter QUIET)

#   sfxt_add_tool_test(<Name> <script under tools/>)
function(sfxt_add_tool_test name script)
    add_test(NAME ${name} COMMAND "${Python3_EXECUTABLE}" -I -B "${SFXT_ROOT}/tools/${script}")
    set_tests_properties(${name} PROPERTIES TIMEOUT 120)
    sfxt_test_labels(${name} script)
endfunction()

if(Python3_Interpreter_FOUND)
    sfxt_add_tool_test(SfxtToolsSfxtLog test_sfxtlog.py)
    sfxt_add_tool_test(SfxtToolsCheckpoints test_checkpoints.py)
    sfxt_add_tool_test(SfxtToolsRefdiff test_refdiff.py)
    sfxt_add_tool_test(SfxtToolsDesyncPair test_desyncpair.py)
    sfxt_add_tool_test(SfxtToolsAddressTable test_address_table.py)
    sfxt_add_tool_test(SfxtToolsCoverageCheck coverage/test_check_coverage.py)
    sfxt_add_tool_test(SfxtToolsCoverageTable coverage/check_coverage.py)
    sfxt_add_tool_test(SfxtToolsRoster roster/test_extract_roster.py)
    # The UDP proxy's tests bind loopback ports.
    sfxt_add_tool_test(SfxtToolsUdpImpair test_udp_impair.py)
    sfxt_test_locks(SfxtToolsUdpImpair loopback_udp_ports)
else()
    message(STATUS "SFxT tools tests: no Python 3 interpreter, not registered")
endif()
