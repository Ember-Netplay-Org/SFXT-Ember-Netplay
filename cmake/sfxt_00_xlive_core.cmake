# Ember's xlive core (src/xlive/core): the GFWL answers behind ITransport, with no Win32 GUI and no game, so unit tests
# link it directly. A static library: XD's xlive.dll wraps it, and each later package adds its own files with
#   target_sources(sfxt_xlive_core PRIVATE ...)
# from its own cmake/sfxt_<NN>_<name>.cmake (BUILD_PLAN §5: only S0 edits CMakeLists.txt).
set(SFXT_XLIVE_DIR "${SFXT_ROOT}/src/xlive")
add_library(sfxt_xlive_core STATIC
    "${SFXT_XLIVE_DIR}/core/LinkProtocol.cxx"
    "${SFXT_XLIVE_DIR}/core/Context.cxx"
    "${SFXT_XLIVE_DIR}/core/Members.cxx"
    "${SFXT_XLIVE_DIR}/core/Log.cxx")
target_include_directories(sfxt_xlive_core PUBLIC "${SFXT_XLIVE_DIR}/include" "${SFXT_XLIVE_DIR}/core")
# windows.h without its min/max macros and its old winsock.h: XliveTypes.hxx includes winsock2.h itself.
target_compile_definitions(sfxt_xlive_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_features(sfxt_xlive_core PUBLIC cxx_std_17)
target_link_libraries(sfxt_xlive_core PUBLIC ws2_32)
# __FILE__ starts at the checkout, as in the sidecar and the launcher.
file(TO_NATIVE_PATH "${SFXT_ROOT}/" SFXT_XLIVE_TRIM)
target_compile_options(sfxt_xlive_core PRIVATE "/d1trimfile:${SFXT_XLIVE_TRIM}")
