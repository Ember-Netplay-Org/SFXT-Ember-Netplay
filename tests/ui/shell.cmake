# SFXT-SHELL (BUILD_PLAN "SFXT-SHELL").
#   SfxtShell  unit: SFxT's own screens' views from made-up rooms (src/sfxt/ui/shell: BoardView and the row builders):
#              Online play's gating, the room board at 2 and 4 members (1v1 line, 2v2 teams), the stage chips from fed
#              facts across a match, the match strip, the blockers in order, the public room cards, Join's plain words,
#              and the screens' rows. No ImGui frame: views and rows only.
sfxt_add_unit_test(NAME SfxtShell LABELS unit
    SOURCES sfxt_shell_test.cxx "${SFXT_ROOT}/src/sfxt/NativeRoom.cxx" ${SFXT_EMBER_UI_SOURCES}
    LIBS sf4e_ui STD 17 TIMEOUT 15)
target_include_directories(SfxtShellTest PRIVATE "${SFXT_ROOT}/src/sfxt" "${SFXT_ROOT}/src/xlive/include" "${CMAKE_SOURCE_DIR}/src")
