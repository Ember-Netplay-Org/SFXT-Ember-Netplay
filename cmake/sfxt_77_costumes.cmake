# Costumes and custom colours (docs/design/EMBER_COSTUMES.md). The game-facing half joins sfxt_game under its rule
# (Windows and Detours only): the custom colours in the loaded save (CustomizeData) and the Customize editor Ember drives
# (CustomizeEditor). A costume's picture has a pure half of its own (sfxt_preview_image: the box, the crop, the shrink,
# the PNG both ways, the framing rule, the cut-out's solve), so its test needs neither Direct3D nor the sidecar, and a
# Direct3D half that reads the frames (PreviewCapture) and draws the figure over two backdrops (TwoBackdrops). The
# shell side (sfxt_ember) drives the mode (SfxtCustomizeFlow, SfxtCostumePass, owned by SfxtCostumes), keeps the pictures
# (SfxtLookCache) and reads the save's colours for the payload and the chips (SfxtSaveColours).
target_sources(sfxt_game PRIVATE "${SFXT_GAME_DIR}/MemoryReader.cxx" "${SFXT_GAME_DIR}/CustomizeData.cxx" "${SFXT_GAME_DIR}/CustomizeEditor.cxx")

add_library(sfxt_preview_image STATIC "${SFXT_ROOT}/src/preview/PreviewImage.cxx" "${SFXT_ROOT}/src/preview/LookFit.cxx"
    "${SFXT_ROOT}/src/preview/CutOut.cxx")
target_include_directories(sfxt_preview_image PUBLIC "${SFXT_ROOT}/src")
target_compile_features(sfxt_preview_image PUBLIC cxx_std_20)
target_compile_options(sfxt_preview_image PRIVATE /W4 /WX /permissive- "/d1trimfile:${SFXT_SOURCE_ROOT}")
target_link_libraries(sfxt_preview_image PUBLIC ZLIB::ZLIB)

# The flows are pure state machines, a library of their own for their tests.
add_library(sfxt_costume_flow STATIC "${SFXT_EMBER_DIR}/SfxtCustomizeFlow.cxx" "${SFXT_EMBER_DIR}/SfxtCostumePass.cxx")
target_include_directories(sfxt_costume_flow PUBLIC "${SFXT_ROOT}/src")
target_compile_features(sfxt_costume_flow PUBLIC cxx_std_20)
target_compile_options(sfxt_costume_flow PRIVATE /W4 /WX /permissive- "/d1trimfile:${SFXT_SOURCE_ROOT}")

target_sources(sfxt_ember PRIVATE "${SFXT_EMBER_DIR}/SfxtCostumes.cxx" "${SFXT_EMBER_DIR}/SfxtLookCache.cxx"
    "${SFXT_EMBER_DIR}/SfxtSaveColours.cxx" "${SFXT_ROOT}/src/preview/PreviewCapture.cxx" "${SFXT_ROOT}/src/preview/TwoBackdrops.cxx")
target_link_libraries(sfxt_ember PRIVATE sfxt_costume_flow sfxt_preview_image)

# The developer's frame grab (SFXT_GRAB): the whole frame as drawn, Ember's shell included, through the same readback.
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/DevGrab.cxx")
target_link_libraries(SfxtSidecar PRIVATE sfxt_preview_image)
