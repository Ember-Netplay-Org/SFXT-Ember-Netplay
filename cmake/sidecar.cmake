# PARKED with the sidecar (see CMakeLists.txt, "Parked"): the sidecar's own target and the room's UI lab, as they were
# defined in the top-level CMakeLists.txt while SF4 Ember's private fork built this project. Not included by the build.
# The sidecar needs its game-side Ember pieces first (sf4e_ui, Sentry); the port design replaces them with the library's
# (notes/sfxt/PORT_DESIGN.md, milestones M1 to M3). When it is re-based, define the target here, include this file before
# the modules in CMakeLists.txt, and drop it and the modules it serves from SFXT_PARKED_MODULES.
set(SFXT_SRC "${CMAKE_CURRENT_SOURCE_DIR}/src/sfxt")
add_library(SfxtSidecar SHARED "${SFXT_SRC}/Sidecar.cxx" "${SFXT_SRC}/Log.cxx" "${SFXT_SRC}/System.cxx" "${SFXT_SRC}/Room.cxx"
    "${SFXT_SRC}/Match.cxx" "${SFXT_SRC}/RoomOverlay.cxx" "${SFXT_SRC}/ui/RoomScreen.cxx" "${SFXT_SRC}/Expiry.cxx" "${SFXT_SRC}/Reports.cxx"
    "${SFXT_SRC}/patch/Patch.cxx" "${SFXT_SRC}/patch/Redirect.cxx")
target_link_libraries(SfxtSidecar PRIVATE ${LIB_DETOURS})
target_include_directories(SfxtSidecar PRIVATE "${DETOURS_INCLUDE_DIR}")
set_target_properties(SfxtSidecar PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
# The binaries name their debug file by name, not by the build PC's path; __FILE__ starts at the checkout.
target_link_options(SfxtSidecar PRIVATE "/PDBALTPATH:%_PDB%")
target_compile_options(SfxtSidecar PRIVATE "/d1trimfile:${SFXT_SOURCE_ROOT}")
# Ember's headers are included as <ui/...>.
target_include_directories(SfxtSidecar PRIVATE "${CMAKE_SOURCE_DIR}/src" "${SFXT_GENERATED}")
find_package(sentry CONFIG REQUIRED)
target_link_libraries(SfxtSidecar PRIVATE imgui::imgui sf4e_ui ggpo::GGPO nlohmann_json::nlohmann_json sentry::sentry
    "d3d9" "ws2_32" "winhttp" "bcrypt")

# The room's lab (src/sfxt/lab/SfxtUiLab.cxx): RoomScreen on fake rooms.
add_executable(SfxtUiLab WIN32 "${SFXT_SRC}/lab/SfxtUiLab.cxx" "${SFXT_SRC}/ui/RoomScreen.cxx")
target_include_directories(SfxtUiLab PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_compile_definitions(SfxtUiLab PRIVATE SF4E_LAB_ASSET_ROOT="${CMAKE_SOURCE_DIR}/assets/selection")
target_link_libraries(SfxtUiLab PRIVATE sf4e_ui "d3d9" "xinput" "shell32")
