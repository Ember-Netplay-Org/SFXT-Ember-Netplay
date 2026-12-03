# The impairment model's Rust half (split from impair.cmake): the bridge's copy (rust/sfxt-bridge/src/impair.rs) against
# tests/data/impair-golden.json through scripts/tests/impair-rust-golden.ps1. Parked with the bridge, which the port retires
# (the top-level CMakeLists.txt).
# The Rust side as a ctest too, so one -L ggpo run proves both implementations agree. The script exits 77 (skipped)
# when no rustc is installed.
find_program(SFXT_PWSH NAMES pwsh)
if(SFXT_PWSH)
    add_test(NAME SfxtImpairRustGolden
        COMMAND ${SFXT_PWSH} -NoProfile -ExecutionPolicy Bypass
            -File "${SFXT_TESTS_DIR}/../scripts/tests/impair-rust-golden.ps1" -OutDir "${CMAKE_CURRENT_BINARY_DIR}/impair-rust")
    sfxt_test_labels(SfxtImpairRustGolden ggpo)
    set_tests_properties(SfxtImpairRustGolden PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77)
else()
    message(STATUS "SfxtImpairRustGolden: pwsh not found, test not registered")
endif()