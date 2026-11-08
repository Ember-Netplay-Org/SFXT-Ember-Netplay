# The e2e harness and its verdict (package E2H), without a game: PowerShell 7 scripts, label script (BUILD_PLAN D16).
#   SfxtE2eVerdict   tests/e2e/verdict_test.ps1: TEST_PLAN §4.3 on the fixture logs in tests/e2e/fixtures
#   SfxtE2eHarness   tests/e2e/harness_test.ps1: the flow language and interpreter, and the two-hub dry run
# The game runs themselves are scripts/e2e/Invoke-E2e.ps1, not ctest.
find_program(SFXT_PWSH NAMES pwsh)
if(SFXT_PWSH)
    foreach(test IN ITEMS Verdict Harness)
        string(TOLOWER "${test}" script)
        add_test(NAME SfxtE2e${test}
            COMMAND ${SFXT_PWSH} -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_CURRENT_LIST_DIR}/${script}_test.ps1)
        sfxt_test_labels(SfxtE2e${test} script)
        set_tests_properties(SfxtE2e${test} PROPERTIES TIMEOUT 120)
    endforeach()
else()
    message(STATUS "SfxtE2eVerdict, SfxtE2eHarness: pwsh not found, tests not registered")
endif()
