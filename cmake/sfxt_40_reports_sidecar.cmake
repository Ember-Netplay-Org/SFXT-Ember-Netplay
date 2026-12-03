# Crash and problem capture, the sidecar's half (split from sfxt_40_reports.cmake): the commit every report names, and
# crashpad's handler and WER module beside the sidecar, where Reports.cxx looks for them (the build folder runs like the
# package: the crash self-tests use it). Parked with the sidecar, see CMakeLists.txt. The crashpad files come from
# vcpkg's sentry-native, which vcpkg.json no longer installs: restore the package with this module.

# The commit, for every report's tags: read on every build (cmake/BuildInfo.cmake, rewritten only when it changed), and
# once at configure so the file is there before the first build.
find_package(Git QUIET)
set(SFXT_BUILD_INFO_ARGS -DGIT_EXECUTABLE=${GIT_EXECUTABLE} -DSFXT_ROOT=${SFXT_ROOT} -DOUT=${SFXT_GENERATED}/BuildInfo.hxx
    -P "${SFXT_ROOT}/cmake/BuildInfo.cmake")
execute_process(COMMAND "${CMAKE_COMMAND}" ${SFXT_BUILD_INFO_ARGS})
add_custom_target(SfxtBuildInfo COMMAND "${CMAKE_COMMAND}" ${SFXT_BUILD_INFO_ARGS}
    BYPRODUCTS "${SFXT_GENERATED}/BuildInfo.hxx" COMMENT "BuildInfo.hxx: the commit" VERBATIM)
add_dependencies(SfxtSidecar SfxtBuildInfo)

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
