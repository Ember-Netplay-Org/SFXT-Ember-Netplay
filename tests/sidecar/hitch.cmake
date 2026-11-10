# HITCH: the frame profile, its gate and its line (plain), and the writer thread the log and the bridge's stdin use
# (Windows threads and files, no game).
sfxt_add_unit_test(NAME SfxtFrameProfile LABELS unit SOURCES frame_profile_test.cxx STD 17 TIMEOUT 15)
target_include_directories(SfxtFrameProfileTest PRIVATE "${SFXT_ROOT}/src/sfxt")
sfxt_add_unit_test(NAME SfxtAsyncWriter LABELS unit
    SOURCES async_writer_test.cxx "${SFXT_ROOT}/src/sfxt/AsyncWriter.cxx" STD 17 TIMEOUT 30)
target_include_directories(SfxtAsyncWriterTest PRIVATE "${SFXT_ROOT}/src/sfxt")
