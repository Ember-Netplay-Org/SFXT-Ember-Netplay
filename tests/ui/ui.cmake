# The room screens (BUILD_PLAN EP and UI1).
#   SfxtNativeRoom   unit: the native room's model (src/sfxt/NativeRoom.cxx) on made-up EmberNet members
#   SfxtUiLabShots   ui: the room's lab draws every state (SfxtUiLab --shot) and walks every action (--walk), on a hidden
#                    window with a Direct3D 9 device (a desktop session, not a service)
sfxt_add_unit_test(NAME SfxtNativeRoom LABELS unit
    SOURCES native_room_test.cxx "${SFXT_ROOT}/src/sfxt/NativeRoom.cxx"
    STD 17 TIMEOUT 15)
target_include_directories(SfxtNativeRoomTest PRIVATE "${SFXT_ROOT}/src/sfxt" "${SFXT_ROOT}/src/xlive/include" "${CMAKE_SOURCE_DIR}/src")

# CMakeLists.txt defines the lab only with Ember's tests on (BUILD_TESTING), which scripts\test.ps1 leaves off.
if(NOT TARGET SfxtUiLab)
    add_executable(SfxtUiLab WIN32 "${SFXT_ROOT}/src/sfxt/lab/SfxtUiLab.cxx" "${SFXT_ROOT}/src/sfxt/ui/RoomScreen.cxx"
        "${SFXT_ROOT}/src/sfxt/NativeRoom.cxx" ${SFXT_ROOM_SOURCES})
    target_include_directories(SfxtUiLab PRIVATE "${CMAKE_SOURCE_DIR}/src" "${SFXT_ROOT}/src/xlive/include")
    target_compile_definitions(SfxtUiLab PRIVATE SF4E_LAB_ASSET_ROOT="${CMAKE_SOURCE_DIR}/assets/selection")
    target_link_libraries(SfxtUiLab PRIVATE sf4e_ui "d3d9" "xinput" "shell32")
    set_target_properties(SfxtUiLab PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
endif()
add_dependencies(SfxtTests SfxtUiLab)

find_program(SFXT_PWSH NAMES pwsh)
if(SFXT_PWSH)
    add_test(NAME SfxtUiLabShots
        COMMAND ${SFXT_PWSH} -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_LIST_DIR}/ui_lab_test.ps1"
            -Lab "$<TARGET_FILE:SfxtUiLab>" -Out "${CMAKE_CURRENT_BINARY_DIR}/ui-lab")
    sfxt_test_labels(SfxtUiLabShots ui)
    set_tests_properties(SfxtUiLabShots PROPERTIES TIMEOUT 120)
else()
    message(STATUS "SfxtUiLabShots: pwsh not found, test not registered")
endif()
