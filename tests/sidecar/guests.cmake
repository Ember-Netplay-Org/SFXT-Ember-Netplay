# GUESTS: the PS3/Vita guest characters' rules (the Community site table, the gate files, each feature's writes on a
# read-only image of the test's own). Links the real Guests.cxx (GuestHooks.cxx needs the game) and OnlineBuild.cxx.
set(SFXT_SIDECAR_SRC "${SFXT_ROOT}/src/sfxt")
sfxt_add_unit_test(NAME SfxtGuests LABELS unit
    SOURCES guests_test.cxx "${SFXT_SIDECAR_SRC}/Guests.cxx" "${SFXT_SIDECAR_SRC}/OnlineBuild.cxx"
    STD 17 TIMEOUT 15)
target_include_directories(SfxtGuestsTest PRIVATE "${SFXT_SIDECAR_SRC}")
