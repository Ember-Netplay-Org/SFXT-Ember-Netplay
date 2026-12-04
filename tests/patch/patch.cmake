# The Ember SFxT Patch core's unit tests (src/sfxt/patch/test, made-up files only).
sfxt_add_unit_test(NAME SfxtPatchCore LABELS unit
    SOURCES "${SFXT_SRC}/patch/test/PatchTest.cxx" "${SFXT_SRC}/patch/Patch.cxx" "${SFXT_SRC}/patch/Redirect.cxx"
    LIBS sfxt_game nlohmann_json::nlohmann_json bcrypt ${LIB_DETOURS} STD 20 TIMEOUT 60)
target_include_directories(SfxtPatchCoreTest PRIVATE "${DETOURS_INCLUDE_DIR}")
target_link_options(SfxtPatchCoreTest PRIVATE "/MANIFESTUAC:level='asInvoker' uiAccess='false'")
