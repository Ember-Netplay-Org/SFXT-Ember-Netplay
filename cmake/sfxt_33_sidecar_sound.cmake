# BETA13: the sidecar's battle sounds in netplay (SidecarSound.cxx: the Actor's sound hooks around the plain
# net/SoundStubs.hxx, which the unit tests link on their own).
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/SidecarSound.cxx")
