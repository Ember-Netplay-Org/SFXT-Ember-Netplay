# SETTINGS (BUILD_PLAN EMBER-UI "Not yet", FIRST-START).
#   SfxtEmberSettings  unit: SF4 Ember's Online Play settings on disk (src/sfxt/ui/EmberSettings.cxx) in a folder of its
#                      own: read back, first start, bad files to the defaults (kept aside), one-step saves, the writer;
#                      what the glue carries (the delay row and Ready, the last room, a created room's delay policy, the
#                      delay a match plays at), and the first start's "no save yet" (src/sfxt/FirstStart.hxx)
sfxt_add_unit_test(NAME SfxtEmberSettings LABELS unit
    SOURCES ember_settings_test.cxx "${SFXT_ROOT}/src/sfxt/NativeRoom.cxx" ${SFXT_EMBER_UI_SOURCES}
    LIBS sf4e_ui STD 17 TIMEOUT 15)
target_include_directories(SfxtEmberSettingsTest PRIVATE "${SFXT_ROOT}/src/sfxt" "${SFXT_ROOT}/src/xlive/include" "${CMAKE_SOURCE_DIR}/src")
