# Crash and problem capture (package CR, BUILD_PLAN §3 CR): xlive's misuse check (src/xlive/core/Crash.cxx;
# CrashDump.hxx is header-only, the launcher and the sidecar include it). The sidecar's half, the commit every report
# names and crashpad's handler beside SfxtSidecar.dll, is sfxt_40_reports_sidecar.cmake (parked, see CMakeLists.txt).
target_sources(sfxt_xlive_core PRIVATE "${SFXT_XLIVE_DIR}/core/Crash.cxx")

# The launcher writes its own crash's dump for the sidecar to send (Launcher.cxx, CrashDump.hxx): the version for its note.
target_include_directories(SfxtLauncher PRIVATE "${SFXT_GENERATED}")
