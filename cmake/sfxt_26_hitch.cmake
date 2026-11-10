# HITCH: slow battle frames. Hitch.cxx times the parts of each battle frame (net/FrameProfile.hxx, plain) and logs the
# slow ones; AsyncWriter.cxx writes the log, the state dumps and the bridge's stdin from threads of their own, so the
# game thread never waits on a disk or a pipe.
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/Hitch.cxx" "${SFXT_SRC}/AsyncWriter.cxx")
