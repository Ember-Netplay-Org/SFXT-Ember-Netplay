# xlive's misuse check (src/xlive/core/Crash.cxx), plain.
sfxt_add_unit_test(NAME SfxtXliveMisuse LABELS unit SOURCES xlive_misuse_test.cxx LIBS sfxt_xlive_core STD 17 TIMEOUT 15)
