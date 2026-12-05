# The menu backdrop (docs/design/EMBER_BACKDROP.md): SFxT's pictures (src/ember/SfxtBackdrop), which the shell shows through
# the library's ui/MenuBackdrop and the launcher's frame decoder serves (the library's platform/MovieFrameService). The
# decoder takes Media Foundation, delay-loaded as the library's launcher takes it: Windows N and Wine may lack it, and the
# launcher must still start there. Nothing decodes video in the game.
add_library(sfxt_backdrop STATIC "${SFXT_EMBER_DIR}/SfxtBackdrop.cxx")
target_include_directories(sfxt_backdrop PUBLIC "${SFXT_ROOT}/src")
target_link_libraries(sfxt_backdrop PUBLIC sfxt_ember_headers)
target_link_libraries(sfxt_ember PUBLIC sfxt_backdrop)
target_link_libraries(SfxtLauncher PRIVATE sfxt_backdrop mfplat mfreadwrite mfuuid windowscodecs oleaut32 delayimp)
target_link_options(SfxtLauncher PRIVATE "/DELAYLOAD:mfplat.dll" "/DELAYLOAD:mfreadwrite.dll")
