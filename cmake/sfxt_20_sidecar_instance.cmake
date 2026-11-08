# SC1: the sidecar's instance (data dir, boot patches, boot room), the OnlineBuild address table and the EmberNet
# client (BUILD_PLAN §3 SC1). EmberNet.h is xlive's frozen C header (I6); the sidecar only includes it, it never links
# xlive (D24).
target_sources(SfxtSidecar PRIVATE
    "${SFXT_SRC}/Instance.cxx"
    "${SFXT_SRC}/OnlineBuild.cxx"
    "${SFXT_SRC}/EmberNetClient.cxx")
target_include_directories(SfxtSidecar PRIVATE "${SFXT_ROOT}/src/xlive/include")
