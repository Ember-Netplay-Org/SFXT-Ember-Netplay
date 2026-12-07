# The controller layer (src/pads, docs/design/EMBER_SHELL.md "Input ownership"): SDL3 on a thread of its own reads every
# pad XInput does not, and SFTK.exe's own XInput and DirectInput imports are answered from what it publishes, as SFV
# Ember's layer does. The layer is the library's (common/XInputLayer, its thread common/XInputLayerThread in
# ember_sdl_pads); SFxT keeps the hook site, the record of the game's reads and the filter's seam. The game reads any pad
# as an XInput slot, Ember's menus read what the game read, and the DirectInput copy of a pad the layer serves is hidden
# by the library's DirectInputFilter (built here from the library's sources: it sits in SF4's sf4e target, not in
# ember_runtime). The shell (sfxt_ember) and the sidecar, which patches the imports and starts the layer, link it.
set(SFXT_PADS_DIR "${SFXT_ROOT}/src/pads")
add_library(sfxt_pads STATIC
    "${SFXT_PADS_DIR}/PadRecord.cxx"
    "${SFXT_PADS_DIR}/XInputWatch.cxx"
    "${SFXT_PADS_DIR}/GameImports.cxx"
    "${SFXT_PADS_DIR}/DirectInputSeam.cxx"
    "${SFXT_EMBER_ROOT}/src/sf4e/sf4e__DirectInputFilter.cxx"
    "${SFXT_EMBER_ROOT}/src/sf4e/sf4e__ImportPatch.cxx")
target_include_directories(sfxt_pads PUBLIC "${SFXT_ROOT}/src")
target_link_libraries(sfxt_pads PUBLIC sfxt_ember_headers ember_sdl_pads spdlog::spdlog dinput8 dxguid)
target_compile_features(sfxt_pads PUBLIC cxx_std_20)
target_compile_options(sfxt_pads PRIVATE "/d1trimfile:${SFXT_SOURCE_ROOT}")
# The layer's own files meet the library's bar (a warning fails the build); the library's two sources build under the
# library's own warning set, as in SF4.
set_source_files_properties("${SFXT_PADS_DIR}/PadRecord.cxx" "${SFXT_PADS_DIR}/XInputWatch.cxx" "${SFXT_PADS_DIR}/GameImports.cxx"
    "${SFXT_PADS_DIR}/DirectInputSeam.cxx" PROPERTIES COMPILE_OPTIONS "/W4;/WX;/permissive-")
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    target_compile_options(sfxt_pads PRIVATE -Wno-missing-field-initializers -Wno-sign-compare -Wno-unused-private-field
        -Wno-reorder-ctor -Wno-missing-braces -Wno-logical-op-parentheses -Wno-unused-function)
endif()

target_link_libraries(sfxt_ember PUBLIC sfxt_pads)
target_link_libraries(SfxtSidecar PRIVATE sfxt_pads)
