# UNLOCK: the notices' rules and the answerer (MenuNotices.cxx), and the instance Documents rules (Documents.hxx), no game.
sfxt_add_unit_test(NAME SfxtMenuNotices LABELS unit
    SOURCES menu_notices_test.cxx "${SFXT_ROOT}/src/sfxt/MenuNotices.cxx" STD 17 TIMEOUT 15)
target_include_directories(SfxtMenuNoticesTest PRIVATE "${SFXT_ROOT}/src/sfxt")
