# xlive's misuse check (src/xlive/core/Crash.cxx), plain. The rest of this area (reports.cmake: the crash kinds through
# the sidecar, the launcher and the bridge) is parked with the sidecar, see the top-level CMakeLists.txt.
sfxt_add_unit_test(NAME SfxtXliveMisuse LABELS unit SOURCES xlive_misuse_test.cxx LIBS sfxt_xlive_core STD 17 TIMEOUT 15)
