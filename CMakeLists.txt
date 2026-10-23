# Street Fighter X Tekken netplay: launcher, sidecar and the room's UI lab.
# Not a project of its own: SF4 Ember Netplay (ember/, its sfxt-host branch) adds this
# directory when configured with -DSFXT_SOURCE_DIR=<this checkout>, and supplies its UI
# library (sf4e_ui), Detours, Dear ImGui and GGPO.
set(SFXT_SRC "${CMAKE_CURRENT_SOURCE_DIR}/src/sfxt")
add_library(SfxtSidecar SHARED "${SFXT_SRC}/Sidecar.cxx" "${SFXT_SRC}/System.cxx" "${SFXT_SRC}/Room.cxx" "${SFXT_SRC}/Match.cxx"
    "${SFXT_SRC}/RoomOverlay.cxx" "${SFXT_SRC}/ui/RoomScreen.cxx")
add_executable(SfxtLauncher "${SFXT_SRC}/Launcher.cxx")
find_path(DETOURS_INCLUDE_DIR "detours/detours.h")
foreach(target SfxtSidecar SfxtLauncher)
    target_link_libraries(${target} PRIVATE ${LIB_DETOURS})
    target_include_directories(${target} PRIVATE "${DETOURS_INCLUDE_DIR}")
    set_target_properties(${target} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
endforeach()
# Ember's headers are included as <ui/...>.
target_include_directories(SfxtSidecar PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(SfxtSidecar PRIVATE imgui::imgui sf4e_ui ggpo::GGPO "d3d9" "ws2_32" "xinput")

if(BUILD_TESTING)
    # The room's lab (src/sfxt/lab/SfxtUiLab.cxx): RoomScreen on fake rooms.
    add_executable(SfxtUiLab WIN32 "${SFXT_SRC}/lab/SfxtUiLab.cxx" "${SFXT_SRC}/ui/RoomScreen.cxx")
    target_include_directories(SfxtUiLab PRIVATE "${CMAKE_SOURCE_DIR}/src")
    target_compile_definitions(SfxtUiLab PRIVATE SF4E_LAB_ASSET_ROOT="${CMAKE_SOURCE_DIR}/assets/selection")
    target_link_libraries(SfxtUiLab PRIVATE sf4e_ui "d3d9" "xinput" "shell32")
endif()
