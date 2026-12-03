# Ember's xlive core (src/xlive/core): what the game's GFWL ordinals answer with no network and no LIVE, with no Win32 GUI
# and no game, so unit tests link it directly. A static library: xlive.dll wraps it (sfxt_30_xlive_dll.cmake), and
# sfxt_40_reports.cmake adds the misuse check to it.
#   Api*.cxx        the ordinals: the local user, the saves' data, the DLC content packages, the guide and offline LIVE
#                   services, and the network ones answered "not available" (ApiNotAvailable.cxx)
#   Content, PBuffer, Overlapped, Notify, Identity, Context, Log   what they answer from
set(SFXT_XLIVE_DIR "${SFXT_ROOT}/src/xlive")
add_library(sfxt_xlive_core STATIC
    "${SFXT_XLIVE_DIR}/core/ApiContent.cxx"
    "${SFXT_XLIVE_DIR}/core/ApiNotAvailable.cxx"
    "${SFXT_XLIVE_DIR}/core/ApiOffline.cxx"
    "${SFXT_XLIVE_DIR}/core/ApiProfile.cxx"
    "${SFXT_XLIVE_DIR}/core/ApiUser.cxx"
    "${SFXT_XLIVE_DIR}/core/Content.cxx"
    "${SFXT_XLIVE_DIR}/core/Context.cxx"
    "${SFXT_XLIVE_DIR}/core/Identity.cxx"
    "${SFXT_XLIVE_DIR}/core/Log.cxx"
    "${SFXT_XLIVE_DIR}/core/Notify.cxx"
    "${SFXT_XLIVE_DIR}/core/Overlapped.cxx"
    "${SFXT_XLIVE_DIR}/core/PBuffer.cxx")
target_include_directories(sfxt_xlive_core PUBLIC "${SFXT_XLIVE_DIR}/include" "${SFXT_XLIVE_DIR}/core")
# windows.h without its min/max macros and its old winsock.h: XliveTypes.hxx includes winsock2.h itself.
target_compile_definitions(sfxt_xlive_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_features(sfxt_xlive_core PUBLIC cxx_std_17)
target_link_libraries(sfxt_xlive_core PUBLIC ws2_32)
# Identity reads the saved player name from ember-settings.json (header-only).
target_link_libraries(sfxt_xlive_core PRIVATE nlohmann_json::nlohmann_json)
# __FILE__ starts at the checkout, as in the sidecar and the launcher.
file(TO_NATIVE_PATH "${SFXT_ROOT}/" SFXT_XLIVE_TRIM)
target_compile_options(sfxt_xlive_core PRIVATE "/d1trimfile:${SFXT_XLIVE_TRIM}")
