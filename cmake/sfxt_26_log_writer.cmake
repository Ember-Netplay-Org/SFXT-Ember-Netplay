# The sidecar's log writer: AsyncWriter.cxx writes the log from a thread of its own, so the game thread never waits on a
# disk.
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/AsyncWriter.cxx")
