# The launcher's window (src/ember/SfxtLauncherWindow, docs/design/EMBER_LAUNCHER.md): the folder, problem and save pages on
# the library's GameMenu in SFxT Ember's theme, with pads through the library's RecoveryController (the launch window's,
# compiled here: the library's ember_launcher is SF4's launcher program). Like the shell, it is src/ember code: the
# launcher reaches it through its header alone, and Ember's settings (the remembered folder) through the library's
# settings store. The library's picture seams are answered by SfxtLauncherSeams (no pictures before the game).
add_library(sfxt_launcher_window STATIC "${SFXT_ROOT}/src/ember/SfxtLauncherWindow.cxx" "${SFXT_ROOT}/src/ember/SfxtLauncherSeams.cxx" "${SFXT_EMBER_ROOT}/src/ui/RecoveryController.cxx")
target_include_directories(sfxt_launcher_window PUBLIC "${SFXT_ROOT}/src" PRIVATE "${SFXT_GENERATED}")
target_link_libraries(sfxt_launcher_window PUBLIC ember_neutral sfxt_ember_product sfxt_ember_adapter sfxt_ember_headers imgui::imgui
    nlohmann_json::nlohmann_json d3d9 dinput8 dxguid xinput9_1_0 windowscodecs ole32 shell32 uuid)
target_compile_definitions(sfxt_launcher_window PRIVATE UNICODE _UNICODE)
target_compile_options(sfxt_launcher_window PRIVATE /W4 /WX /permissive- "/d1trimfile:${SFXT_SOURCE_ROOT}")
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    target_compile_options(sfxt_launcher_window PRIVATE -Wno-missing-field-initializers -Wno-sign-compare -Wno-unused-private-field
        -Wno-reorder-ctor -Wno-missing-braces -Wno-logical-op-parentheses -Wno-unused-function)
endif()
target_link_libraries(SfxtLauncher PRIVATE sfxt_launcher_window)# Where the game reads its language from (src/sfxt/net/GameLanguage): the sidecar's fingerprint and the launcher's seed of
# Ember's own language.cfg read it the same way.
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/net/GameLanguage.cxx")
target_sources(SfxtLauncher PRIVATE "${SFXT_SRC}/net/GameLanguage.cxx")