# Training's Ember side (docs/design/EMBER_TRAINING.md): the launch the picks make and the dummy's team in the pick file.
sfxt_add_unit_test(NAME SfxtTraining LABELS unit SOURCES SfxtTrainingTests.cxx doctest_main.cxx
    LIBS sfxt_ember doctest::doctest STD 20 TIMEOUT 30)
