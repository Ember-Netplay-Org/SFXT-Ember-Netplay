# A netplay desync's report (src/ember/SfxtDesyncReport, SfxtDesyncReporter; the library's docs/design/DESYNC_REPORTS.md):
# the room client's check (SfxtVerification) writes it down in Ember's settings folder and the launcher's courier (the
# library's DesyncCourier, in ember_neutral) sends it to the report intake. The report names SFxT's source revision
# (SfxtBuildIdentity.hxx, written by the library's script on every build; the header changes only when the revision
# does), and the launcher its version, for the report's channel.
target_sources(sfxt_ember PRIVATE "${SFXT_EMBER_DIR}/SfxtDesyncReport.cxx" "${SFXT_EMBER_DIR}/SfxtDesyncReporter.cxx")
set(SFXT_IDENTITY_DIR "${SFXT_GENERATED}/identity")
add_custom_target(sfxt_build_identity
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${SFXT_ROOT}" "-DOUTPUT=${SFXT_IDENTITY_DIR}/SfxtBuildIdentity.hxx"
        -P "${SFXT_EMBER_ROOT}/cmake/sf4e_build_identity.cmake"
    BYPRODUCTS "${SFXT_IDENTITY_DIR}/SfxtBuildIdentity.hxx"
    VERBATIM)
add_dependencies(sfxt_ember sfxt_build_identity)
target_include_directories(sfxt_ember PRIVATE "${SFXT_IDENTITY_DIR}")
target_include_directories(SfxtLauncher PRIVATE "${SFXT_GENERATED}")
