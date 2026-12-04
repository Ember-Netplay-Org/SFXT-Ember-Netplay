# The writer thread the log uses (Windows threads and files, no game).
sfxt_add_unit_test(NAME SfxtAsyncWriter LABELS unit
    SOURCES async_writer_test.cxx "${SFXT_ROOT}/src/sfxt/AsyncWriter.cxx" STD 17 TIMEOUT 30)
target_include_directories(SfxtAsyncWriterTest PRIVATE "${SFXT_ROOT}/src/sfxt")
