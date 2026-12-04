# COLOURS: the console colour customs' rules (table, swatches, the table fill's sites on a read-only page). Links the
# real ConsoleColours.cxx (its Apply needs the game, so only the pure parts run) with the Log stand-in, and the game layer
# (sfxt_game: the port's address table, the hook set its Apply goes through).
set(SFXT_SIDECAR_SRC "${SFXT_ROOT}/src/sfxt")
sfxt_add_unit_test(NAME SfxtConsoleColours LABELS unit
    SOURCES console_colours_test.cxx log_stub.cxx "${SFXT_SIDECAR_SRC}/ConsoleColours.cxx"
    LIBS sfxt_game STD 20 TIMEOUT 15)
target_include_directories(SfxtConsoleColoursTest PRIVATE "${SFXT_SIDECAR_SRC}" "${SFXT_ROOT}/src" "${DETOURS_INCLUDE_DIR}")
