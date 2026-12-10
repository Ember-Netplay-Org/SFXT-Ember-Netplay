# Item 27: the xlive.dll the game runs on, Ember's or the game's own XLiveLessNess (whose SFxT module rewrites the game's
# code), named in the room's build id (src/sfxt/RunningXlive.hxx). It reads the loaded xlive.dll's version resource.
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/RunningXlive.cxx")
target_link_libraries(SfxtSidecar PRIVATE version)
