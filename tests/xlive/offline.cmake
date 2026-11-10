# COMPAT: the offline ordinals Ember took over from the compat stub (XLIVE_API §10b, BUILD_PLAN D23): each group as the
# game calls it, the save envelope on Ember's protected data (with the e2e seed save when it is on this PC) and the
# launcher's carry-over of a save made under XLiveLessNess, and (DEV only) Ember's xlive.dll against the stub itself.
sfxt_add_unit_test(NAME SfxtXliveOffline LABELS unit SOURCES offline_test.cxx LIBS sfxt_xlive_core STD 17 TIMEOUT 30)
sfxt_add_unit_test(NAME SfxtXliveSaves LABELS unit SOURCES saves_test.cxx LIBS sfxt_xlive_core STD 17 TIMEOUT 60)
target_include_directories(SfxtXliveSavesTest PRIVATE "${SFXT_SRC}")
# Skips (77) without the stub: it is read from the install (or SFXT_COMPAT_STUB), never copied or shipped.
sfxt_add_unit_test(NAME SfxtXliveCompatDiff LABELS unit SOURCES compat_diff_test.cxx LIBS sfxt_xlive_core STD 17
    TIMEOUT 30 SKIP_RETURN_CODE 77)
target_compile_definitions(SfxtXliveCompatDiffTest PRIVATE SFXT_XLIVE_DLL="$<TARGET_FILE:xlive>")
add_dependencies(SfxtXliveCompatDiffTest xlive)
