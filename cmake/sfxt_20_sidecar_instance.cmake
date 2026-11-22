# SC1: the sidecar's instance (data dir, boot patches, boot room), the OnlineBuild address table, the console colour
# customs (COLOURS), the PS3/Vita guest characters (GUESTS) and the EmberNet client (BUILD_PLAN §3 SC1). EmberNet.h is xlive's frozen C header (I6) and DataDir.hxx the header-only I11 data-dir
# rule xlive shares; the sidecar only includes them, it never links xlive (D24).
target_sources(SfxtSidecar PRIVATE
    "${SFXT_SRC}/Instance.cxx"
    "${SFXT_SRC}/OnlineBuild.cxx"
    "${SFXT_SRC}/ConsoleColours.cxx"
    "${SFXT_SRC}/Guests.cxx"
    "${SFXT_SRC}/GuestHooks.cxx"
    "${SFXT_SRC}/EmberNetClient.cxx")
target_include_directories(SfxtSidecar PRIVATE "${SFXT_ROOT}/src/xlive/include" "${SFXT_ROOT}/src/xlive/core")
