# Writes BuildInfo.hxx (SFXT_EMBER_COMMIT: HEAD, "-dirty" with tracked changes) when the commit changed, run by
# cmake -P on every build (sfxt_40_reports.cmake's SfxtBuildInfo target), not only at configure: a lab's configure
# wrapper skips configure while its arguments match, which left the stamp of the last configure's commit.
# In: GIT_EXECUTABLE (may be empty), SFXT_ROOT, OUT.
set(commit "unknown")
set(dirty "")
if(GIT_EXECUTABLE)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${SFXT_ROOT}" rev-parse --short=12 HEAD
        OUTPUT_VARIABLE head OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE result)
    if(result EQUAL 0 AND head)
        set(commit "${head}")
    endif()
    # --no-optional-locks: a build never takes index.lock, so a git commit run beside it does not fail.
    execute_process(COMMAND "${GIT_EXECUTABLE}" --no-optional-locks -C "${SFXT_ROOT}" status --porcelain --untracked-files=no
        OUTPUT_VARIABLE dirty OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
if(dirty)
    string(APPEND commit "-dirty")
endif()
file(WRITE "${OUT}.new" "#pragma once\n#define SFXT_EMBER_COMMIT \"${commit}\"\n")
file(COPY_FILE "${OUT}.new" "${OUT}" ONLY_IF_DIFFERENT)
file(REMOVE "${OUT}.new")
