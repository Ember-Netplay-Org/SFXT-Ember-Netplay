# The xlive.dll a game runs on, as rooms compare it (src/sfxt/XliveIdentity.hxx, item 27): the product rule, this test
# process (no xlive.dll), the build id's words, and the version-resource reader on a file without one.
sfxt_add_unit_test(NAME SfxtXliveIdentity LABELS unit
    SOURCES xlive_identity_test.cxx "${SFXT_ROOT}/src/sfxt/XliveIdentity.cxx"
    LIBS version STD 20 TIMEOUT 15)
target_include_directories(SfxtXliveIdentityTest PRIVATE "${SFXT_ROOT}/src/sfxt" "${SFXT_ROOT}/src")
