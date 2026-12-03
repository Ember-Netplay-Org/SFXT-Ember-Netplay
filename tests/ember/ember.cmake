# SFxT's adapter for the Ember library (src/ember): the roster and the pick codec, and the codec's round trips. Pure
# code; the adapter links the library's neutral set (the top-level CMakeLists.txt).
sfxt_add_unit_test(NAME SfxtPick LABELS unit SOURCES SfxtPickTests.cxx doctest_main.cxx
    LIBS sfxt_ember_adapter doctest::doctest STD 20 TIMEOUT 30)
