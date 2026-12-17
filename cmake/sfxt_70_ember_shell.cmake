# M2: Ember's shell in the game (docs/design/EMBER_SHELL.md). The game-facing half joins sfxt_game under its rule (Windows,
# Direct3D 9 and Detours only): the device's hooks, the game's display mode, the game's error box, the main menu's LIVE
# Battle item, the menu pads' owner and where modules are. The library glue is src/ember, the only code
# that includes the library's ui/, session/ and sf4e/ headers: SFxT Ember's identity with its embedded mark, its catalog
# (in the adapter, beside the pick codec it hands on), and the runtime's host, the game adapter, the shell, the D3D9
# overlay and the display window, which the sidecar links (CMakeLists.txt).
target_sources(sfxt_game PRIVATE "${SFXT_GAME_DIR}/D3D9Hooks.cxx" "${SFXT_GAME_DIR}/DisplayMode.cxx"
    "${SFXT_GAME_DIR}/GameErrorBox.cxx" "${SFXT_GAME_DIR}/MainMenuItems.cxx" "${SFXT_GAME_DIR}/MenuPadHold.cxx"
    "${SFXT_GAME_DIR}/ModulePlace.cxx")
target_link_libraries(sfxt_game PUBLIC d3d9)

set(SFXT_EMBER_DIR "${SFXT_ROOT}/src/ember")
target_sources(sfxt_ember_adapter PRIVATE "${SFXT_EMBER_DIR}/SfxtCatalog.cxx")

# The identity (ember::Product()), in a library of its own so the sidecar and the tests link the one definition.
include("${SFXT_EMBER_ROOT}/cmake/sf4e_embed.cmake")
add_library(sfxt_ember_product STATIC "${SFXT_EMBER_DIR}/SfxtProduct.cxx")
target_link_libraries(sfxt_ember_product PRIVATE sfxt_ember_headers)
# Its ranks are SfxtRanks.hxx's table (src/ember), which the picture store reads too.
target_include_directories(sfxt_ember_product PRIVATE "${SFXT_ROOT}/src")
# The account service friends live on (ProductIdentity::accountService): SF4 Ember's production bridge, as the library
# hands it over (cmake/ember-library EMBER_ACCOUNT_SERVICE; -DEMBER_ACCOUNT_SERVICE=<origin> points a test build at a
# staging or local bridge, and an empty one keeps friends on SFxT's own bridge), as SFV Ember's build does.
target_compile_definitions(sfxt_ember_product PRIVATE "SF4E_ACCOUNT_SERVICE=\"${EMBER_ACCOUNT_ORIGIN}\"")
sf4e_embed_brand_mark(sfxt_ember_product "${SFXT_ROOT}/assets/brand/sfxt-ember-mark.rgba")

add_library(sfxt_ember STATIC
    "${SFXT_EMBER_DIR}/EmberHost.cxx"
    "${SFXT_EMBER_DIR}/JobThread.cxx"
    "${SFXT_EMBER_DIR}/PlayerName.cxx"
    "${SFXT_EMBER_DIR}/SfxtDisplayWindow.cxx"
    "${SFXT_EMBER_DIR}/SfxtFightChat.cxx"
    "${SFXT_EMBER_DIR}/SfxtGame.cxx"
    "${SFXT_EMBER_DIR}/SfxtSteam.cxx"
    "${SFXT_EMBER_DIR}/SfxtLinkSeams.cxx"
    "${SFXT_EMBER_DIR}/SfxtOverlay.cxx"
    "${SFXT_EMBER_DIR}/SfxtPads.cxx"
    "${SFXT_EMBER_DIR}/SfxtPickDraw.cxx"
    "${SFXT_EMBER_DIR}/SfxtPickPages.cxx"
    "${SFXT_EMBER_DIR}/SfxtPickStore.cxx"
    "${SFXT_EMBER_DIR}/SfxtPictures.cxx"
    "${SFXT_EMBER_DIR}/SfxtSelection.cxx"
    "${SFXT_EMBER_DIR}/SfxtSelectionScreen.cxx"
    "${SFXT_EMBER_DIR}/SfxtSettings.cxx"
    "${SFXT_EMBER_DIR}/SfxtShell.cxx")
# The sidecar's generated Version.hxx (the build id names the version).
target_include_directories(sfxt_ember PRIVATE "${SFXT_GENERATED}")
# The library first, its neutral set named before Dear ImGui: it carries Ember's Win32 backend for Dear ImGui (ui/backends),
# whose definitions must be the ones linked, ahead of the package's own imgui_impl_win32. ember_d3d9_art is the library's
# Direct3D 9 picture uploader for SelectionArt.
target_link_libraries(sfxt_ember PUBLIC ember_runtime ember_neutral ember_d3d9_art sfxt_ember_adapter sfxt_ember_product sfxt_picker_art sfxt_game sfxt_game_devices sfxt_ember_headers
    imgui::imgui nlohmann_json::nlohmann_json spdlog::spdlog d3d9 bcrypt)
target_compile_options(sfxt_ember PRIVATE /W4 /WX /permissive- "/d1trimfile:${SFXT_SOURCE_ROOT}")
# clang-cl's warnings that the library's own headers raise under /W4, which the library turns off on its targets
# (cmake/ember-library), turned off here too.
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    target_compile_options(sfxt_ember PRIVATE -Wno-missing-field-initializers -Wno-sign-compare -Wno-unused-private-field
        -Wno-reorder-ctor -Wno-missing-braces -Wno-logical-op-parentheses -Wno-unused-function)
endif()

# Ember's own pictures the shell draws (its input prompts and the country flags), SFxT Ember's menu backdrop
# (ProductIdentity's menuBackdrop) and every costume's picture for the picker, beside the sidecar as the package lays
# them out: the overlay's SelectionArt reads <sidecar folder>\assets\input, assets\flags and assets\brand, and
# SfxtLookCache fills the player's pictures' folder from assets\looks. The helper (sf4-net.exe) is built apart, by
# scripts/build-helper.ps1.
add_custom_target(SfxtShellAssets ALL
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${SFXT_EMBER_ROOT}/assets/input" "${CMAKE_BINARY_DIR}/sfxt/assets/input"
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${CMAKE_BINARY_DIR}/sfxt/assets/looks" # a look taken out of the set leaves the package
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${SFXT_ROOT}/assets/looks" "${CMAKE_BINARY_DIR}/sfxt/assets/looks"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${SFXT_EMBER_ROOT}/assets/flags" "${CMAKE_BINARY_DIR}/sfxt/assets/flags"
    COMMAND "${CMAKE_COMMAND}" -E copy "${SFXT_ROOT}/assets/brand/sfxt-ember-menu-background.png"
        "${CMAKE_BINARY_DIR}/sfxt/assets/brand/sfxt-ember-menu-background.png"
    VERBATIM)
