# M1: the XLLN host trace's call order (TRACE_SPEC §2), replayed against the xlive core on the fake hub with a guest
# member playing the rest of the room (BUILD_PLAN §3 M1). The sequence is data, in tests/xlive/data/.
sfxt_add_unit_test(NAME SfxtXliveTraceReplay LABELS unit SOURCES trace_replay_test.cxx
    LIBS sfxt_xlive_core STD 17 TIMEOUT 30)
target_compile_definitions(SfxtXliveTraceReplayTest PRIVATE SFXT_TRACE_DATA_DIR="${CMAKE_CURRENT_LIST_DIR}/data")
