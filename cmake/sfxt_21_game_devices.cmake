# GD: the game's input devices and menu pads (src/sfxt/GameDevices): the pad manager's four entries, the device list's
# RTTI classes, the keyboard a pad update saw pressed, and the menu-device choice. Fast boot's title pick, SfxtInput's
# fight binding (AssignToSide) and Match.cxx's pad update read it; its rules unit-test without the game
# (tests/sidecar/game_devices.cmake).
add_library(sfxt_game_devices STATIC "${SFXT_SRC}/GameDevices.cxx")
target_include_directories(sfxt_game_devices PUBLIC "${SFXT_ROOT}/src")
target_compile_features(sfxt_game_devices PUBLIC cxx_std_20)
target_compile_options(sfxt_game_devices PRIVATE /W4 /WX /permissive- "/d1trimfile:${SFXT_SOURCE_ROOT}")
# The launcher compiles FastBoot.cxx for sfxt.env and gets the pick's one classifier from here; the sidecar gets the
# library through sfxt_ember (sfxt_70_ember_shell.cmake).
target_link_libraries(SfxtLauncher PRIVATE sfxt_game_devices)
