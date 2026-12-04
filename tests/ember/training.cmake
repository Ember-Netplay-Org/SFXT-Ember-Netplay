# Training's Ember side (docs/design/EMBER_TRAINING.md): the launch the picks make, the dummy's team in the pick file and
# the frame meter's classification of SFxT's fighters.
sfxt_add_unit_test(NAME SfxtTraining LABELS unit SOURCES SfxtTrainingTests.cxx SfxtMeterTests.cxx doctest_main.cxx
    "${SFXT_TESTS_DIR}/sidecar/log_stub.cxx"
    LIBS sfxt_ember doctest::doctest STD 20 TIMEOUT 30)
