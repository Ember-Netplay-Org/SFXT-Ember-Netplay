# The bridge's native room over real Iroh (package BR2): scripts/tests/bridge-star-public.ps1 runs the ignored
# public_star test of rust/sfxt-bridge/tests/mesh.rs with the public route and then relays only. Label network (D16):
# it needs the internet; the script exits 77 (skipped) without cargo or a route to Iroh's relays. The --local mesh,
# GGPO and impairment tests are plain cargo tests, run by scripts/test.ps1 after ctest.
find_program(SFXT_PWSH NAMES pwsh)
if(SFXT_PWSH)
    add_test(NAME SfxtBridgeStarPublic
        COMMAND ${SFXT_PWSH} -NoProfile -ExecutionPolicy Bypass
            -File "${SFXT_TESTS_DIR}/../scripts/tests/bridge-star-public.ps1"
            -TargetDir "${CMAKE_BINARY_DIR}/bridge")
    sfxt_test_labels(SfxtBridgeStarPublic network)
    set_tests_properties(SfxtBridgeStarPublic PROPERTIES TIMEOUT 900 SKIP_RETURN_CODE 77)
else()
    message(STATUS "SfxtBridgeStarPublic: pwsh not found, test not registered")
endif()