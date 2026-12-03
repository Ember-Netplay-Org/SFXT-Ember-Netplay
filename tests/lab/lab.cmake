# The in-game lab's pieces that run without the game (src/lab, cmake/sfxt_63_lab.cmake): LabBot's determinism and styles,
# the lab's switches, the state dump's format, and the frame record's lines (which tools/refdiff.py reads).
sfxt_add_unit_test(NAME SfxtLabBot LABELS unit SOURCES lab_bot_test.cxx LIBS sfxt_lab STD 20 TIMEOUT 30)
sfxt_add_unit_test(NAME SfxtLabStateDump LABELS unit SOURCES state_dump_test.cxx LIBS sfxt_lab STD 20 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtLabFrameRecord LABELS unit SOURCES frame_record_test.cxx LIBS sfxt_lab STD 20 TIMEOUT 15)
