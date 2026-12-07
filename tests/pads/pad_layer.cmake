# The controller layer's pure parts (the library's common/XInputLayer, SFxT's src/pads): the slot rule, the slots'
# answers to the game's XInput reads, the layer's settling, the record of the game's reads and the DirectInput copies the
# library's filter hides through the seam. Built from the layer's SDL-free sources, so no SDL and no game.
sfxt_add_unit_test(NAME SfxtPadLayer LABELS unit
    SOURCES pad_layer_test.cxx "${SFXT_EMBER_ROOT}/src/common/XInputLayer.cxx" "${SFXT_ROOT}/src/pads/PadRecord.cxx"
        "${SFXT_ROOT}/src/pads/DirectInputSeam.cxx"
    LIBS sfxt_ember_headers STD 20 TIMEOUT 15)
target_include_directories(SfxtPadLayerTest PRIVATE "${SFXT_ROOT}/src")

# What XInput has in its slots, learned off the game thread (src/pads/XInputWatch).
sfxt_add_unit_test(NAME SfxtXInputWatch LABELS unit
    SOURCES xinput_watch_test.cxx "${SFXT_ROOT}/src/pads/XInputWatch.cxx"
    LIBS sfxt_ember_headers STD 20 TIMEOUT 15)
target_include_directories(SfxtXInputWatchTest PRIVATE "${SFXT_ROOT}/src")
