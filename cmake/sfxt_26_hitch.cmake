# HITCH: slow battle frames. Hitch.cxx times the parts of each battle frame (net/FrameProfile.hxx, plain) and logs the
# slow ones; AsyncWriter.cxx writes the log and the state dumps from a thread of its own, so the game thread never
# waits on a disk.
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/Hitch.cxx" "${SFXT_SRC}/AsyncWriter.cxx")
