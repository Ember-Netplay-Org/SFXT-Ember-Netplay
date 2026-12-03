# UNLOCK: the instance's own Documents folder for per-instance saves (Documents.cxx, SFXT_DOCUMENTS=instance; docs/design/online/NOTICES.md).
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/Documents.cxx")
target_link_libraries(SfxtSidecar PRIVATE shell32)
