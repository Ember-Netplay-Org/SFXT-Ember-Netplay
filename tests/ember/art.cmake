# The picker's art pipeline (cmake/sfxt_64_picker_art.cmake): the game's containers read from synthetic and hostile
# bytes, the patch-over-resource lookup, which entry is each fighter's and stage's picture, and the select grids, all
# on game folders the tests build themselves. No game bytes are in the repository; SfxtArtProbe runs the same code on
# a real game folder (tools/art/dump_art.py).
sfxt_add_unit_test(NAME SfxtPickerArt LABELS unit
    SOURCES SfxtArchiveTests.cxx SfxtArtIndexTests.cxx SfxtDdsTests.cxx SfxtSelectLayoutTests.cxx doctest_main.cxx
    LIBS sfxt_picker_art doctest::doctest STD 20 TIMEOUT 60)
