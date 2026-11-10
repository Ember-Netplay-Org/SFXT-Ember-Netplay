# Package CR: every SFXT_CRASH_TEST kind (I11) through the built sidecar, launcher and bridge to a local
# Bugsink-compatible sink in the test (loopback only, no network). SfxtCrashHost is the stand-in game that loads the
# sidecar. The bridge's kinds are skipped when scripts\build.ps1 has not built out\bridge\release\sfxt-bridge.exe.
find_package(ZLIB REQUIRED)
add_executable(SfxtCrashHost "${CMAKE_CURRENT_LIST_DIR}/crash_host.cxx")
add_dependencies(SfxtTests SfxtCrashHost)

sfxt_add_unit_test(NAME SfxtCrashReports LABELS unit SOURCES crash_reports_test.cxx
    LIBS ZLIB::ZLIB ws2_32 shell32 STD 17 TIMEOUT 900)
target_compile_definitions(SfxtCrashReportsTest PRIVATE
    SFXT_SIDECAR_DLL="$<TARGET_FILE:SfxtSidecar>" SFXT_CRASH_HOST="$<TARGET_FILE:SfxtCrashHost>"
    SFXT_LAUNCHER_EXE="$<TARGET_FILE:SfxtLauncher>" SFXT_BRIDGE_EXE="${CMAKE_BINARY_DIR}/bridge/release/sfxt-bridge.exe")
add_dependencies(SfxtCrashReportsTest SfxtCrashHost SfxtSidecar SfxtLauncher xlive)
# One at a time with the other tests that start processes from the build folder.
set_tests_properties(SfxtCrashReports PROPERTIES RUN_SERIAL TRUE)

# xlive's misuse check (src/xlive/core/Crash.cxx), plain.
sfxt_add_unit_test(NAME SfxtXliveMisuse LABELS unit SOURCES xlive_misuse_test.cxx LIBS sfxt_xlive_core STD 17 TIMEOUT 15)

# The symbols' identity check (scripts/PdbIdentity.psm1) on the built binaries and on made-up files.
find_program(SFXT_PWSH NAMES pwsh)
if(SFXT_PWSH)
    add_test(NAME SfxtPdbIdentity
        COMMAND ${SFXT_PWSH} -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_LIST_DIR}/pdb_identity_test.ps1"
            -Build "${CMAKE_BINARY_DIR}")
    sfxt_test_labels(SfxtPdbIdentity unit script)
    set_tests_properties(SfxtPdbIdentity PROPERTIES TIMEOUT 120)
endif()
