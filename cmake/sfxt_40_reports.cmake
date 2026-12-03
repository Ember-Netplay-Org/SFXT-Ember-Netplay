# Crash and problem capture (package CR, BUILD_PLAN §3 CR): xlive's misuse check (src/xlive/core/Crash.cxx;
# CrashDump.hxx is header-only).
target_sources(sfxt_xlive_core PRIVATE "${SFXT_XLIVE_DIR}/core/Crash.cxx")
