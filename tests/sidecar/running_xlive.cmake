# The xlive.dll a game runs on, as rooms compare it (src/sfxt/RunningXlive.hxx, item 27): the product rule, this test
# process (no xlive.dll), the build id's words, and the version-resource reader on a file without one.
sfxt_add_unit_test(NAME SfxtRunningXlive LABELS unit
    SOURCES running_xlive_test.cxx "${SFXT_ROOT}/src/sfxt/RunningXlive.cxx"
    LIBS version STD 20 TIMEOUT 15)
target_include_directories(SfxtRunningXliveTest PRIVATE "${SFXT_ROOT}/src/sfxt" "${SFXT_ROOT}/src")
# Ember's own xlive.dll as built: a version resource that names Ember's product (read, never loaded).
target_compile_definitions(SfxtRunningXliveTest PRIVATE SFXT_XLIVE_DLL="$<TARGET_FILE:xlive>")
add_dependencies(SfxtRunningXliveTest xlive)
