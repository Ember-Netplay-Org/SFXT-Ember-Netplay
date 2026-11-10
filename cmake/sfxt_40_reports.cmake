# Crash and problem capture with symbols (package CR, BUILD_PLAN §3 CR): the commit every report names, xlive's misuse
# check, and crashpad's handler and WER module beside the sidecar, where Reports.cxx looks for them (the build folder
# runs like the package: the crash self-tests use it).

# The commit, for every report's tags: read at configure time (scripts/build.ps1 configures each build).
find_package(Git QUIET)
set(SFXT_EMBER_COMMIT "unknown")
set(SFXT_DIRTY "")
if(GIT_EXECUTABLE)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${SFXT_ROOT}" rev-parse --short=12 HEAD
        OUTPUT_VARIABLE SFXT_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE SFXT_COMMIT_RESULT)
    if(SFXT_COMMIT_RESULT EQUAL 0 AND SFXT_COMMIT)
        set(SFXT_EMBER_COMMIT "${SFXT_COMMIT}")
    endif()
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${SFXT_ROOT}" status --porcelain --untracked-files=no
        OUTPUT_VARIABLE SFXT_DIRTY OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
if(SFXT_DIRTY)
    string(APPEND SFXT_EMBER_COMMIT "-dirty")
endif()
file(WRITE "${SFXT_GENERATED}/BuildInfo.hxx.in" "#pragma once\n#define SFXT_EMBER_COMMIT \"@SFXT_EMBER_COMMIT@\"\n")
configure_file("${SFXT_GENERATED}/BuildInfo.hxx.in" "${SFXT_GENERATED}/BuildInfo.hxx" @ONLY)

# xlive's misuse check (src/xlive/core/Crash.cxx); CrashDump.hxx is header-only (the launcher and the sidecar include it).
target_sources(sfxt_xlive_core PRIVATE "${SFXT_XLIVE_DIR}/core/Crash.cxx")

# crashpad_handler.exe and crashpad_wer.dll from vcpkg's sentry-native, copied beside SfxtSidecar.dll after each link.
find_program(SFXT_CRASHPAD_HANDLER crashpad_handler
    PATHS "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools/sentry-native" NO_DEFAULT_PATH)
find_file(SFXT_CRASHPAD_WER crashpad_wer.dll
    PATHS "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin" NO_DEFAULT_PATH)
if(SFXT_CRASHPAD_HANDLER)
    add_custom_command(TARGET SfxtSidecar POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${SFXT_CRASHPAD_HANDLER}" "$<TARGET_FILE_DIR:SfxtSidecar>"
        VERBATIM)
endif()
if(SFXT_CRASHPAD_WER)
    add_custom_command(TARGET SfxtSidecar POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${SFXT_CRASHPAD_WER}" "$<TARGET_FILE_DIR:SfxtSidecar>"
        VERBATIM)
endif()

# The launcher writes its own crash's dump for the sidecar to send (Launcher.cxx, CrashDump.hxx): the version for its note.
target_include_directories(SfxtLauncher PRIVATE "${SFXT_GENERATED}")
