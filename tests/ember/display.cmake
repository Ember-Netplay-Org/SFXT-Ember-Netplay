# The Borderless setting's store and load (src/ember/SfxtDisplayWindow.hxx BorderlessFrom over the library's SettingsStore
# and its preferences reader): off until turned on, kept by a save and a read, and out of the way of the other settings.
sfxt_add_unit_test(NAME SfxtDisplaySettings LABELS unit
    SOURCES display_settings_test.cxx doctest_main.cxx "${SFXT_TESTS_DIR}/sidecar/log_stub.cxx"
    LIBS sfxt_ember doctest::doctest STD 20 TIMEOUT 15)
