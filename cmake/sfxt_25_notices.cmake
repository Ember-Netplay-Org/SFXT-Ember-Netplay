# Ember's own Documents folder: its save and the game's settings apart from every other install (Documents.cxx).
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/Documents.cxx")
target_link_libraries(SfxtSidecar PRIVATE shell32)
