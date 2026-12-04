# SC1: the sidecar's instance (data dir, boot patches), the console colour customs
# (COLOURS), every costume in the data offered in the menus (CostumeLicences) and the PS3/Vita guest characters (GUESTS) (BUILD_PLAN §3 SC1). DataDir.hxx (the header-only I11 data-dir
# rule) and OneGame.hxx are xlive's, shared; the sidecar only includes them, it never links xlive (D24).
target_sources(SfxtSidecar PRIVATE
    "${SFXT_SRC}/Instance.cxx"
    "${SFXT_SRC}/GuestSites.cxx"
    "${SFXT_SRC}/ConsoleColours.cxx"
    "${SFXT_SRC}/CostumeLicences.cxx"
    "${SFXT_SRC}/Guests.cxx"
    "${SFXT_SRC}/GuestHooks.cxx")
target_include_directories(SfxtSidecar PRIVATE "${SFXT_ROOT}/src/xlive/core")
