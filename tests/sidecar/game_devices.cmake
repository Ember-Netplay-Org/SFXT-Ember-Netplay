# GD: the game's devices and menu pads (GameDevices.cxx): the menu-device choice, the RTTI class classification and the
# fight's local entry over a fake device list and a fake pad manager (the game's PadAssign usercall is faked).
sfxt_add_unit_test(NAME SfxtGameDevices LABELS unit
    SOURCES game_devices_test.cxx
    LIBS sfxt_game_devices STD 20 TIMEOUT 15)
target_include_directories(SfxtGameDevicesTest PRIVATE "${SFXT_ROOT}/src/sfxt" "${SFXT_ROOT}/src")
