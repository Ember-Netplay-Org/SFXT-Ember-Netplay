# UNLOCK: the game's notices on the way to the main menu (MenuNotices.cxx, the plain rules; Match.cxx wires them) and
# the instance's own Documents folder for e2e saves (Documents.cxx, SFXT_DOCUMENTS=instance; docs/design/online/NOTICES.md).
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/MenuNotices.cxx" "${SFXT_SRC}/Documents.cxx")
target_link_libraries(SfxtSidecar PRIVATE shell32)
