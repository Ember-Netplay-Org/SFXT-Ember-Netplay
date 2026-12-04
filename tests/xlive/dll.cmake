# Ember's xlive.dll (package XD): its export table, the DLL as the game meets it, and the launcher's import redirect on a
# stand-in game. The probe modules are built here only, each in a folder of its own so none of them is named like a
# module the tests load from the build folder.
set(SFXT_PROBE_DIR "${CMAKE_CURRENT_LIST_DIR}/probe")
set(SFXT_PROBE_OUT "${CMAKE_CURRENT_BINARY_DIR}/probe")

function(sfxt_probe_dll target output def)
    add_library(${target} SHARED "${SFXT_PROBE_DIR}/probe_dll.cxx" "${SFXT_PROBE_DIR}/${def}")
    set_target_properties(${target} PROPERTIES OUTPUT_NAME ${output}
        RUNTIME_OUTPUT_DIRECTORY "${SFXT_PROBE_OUT}/${target}" ARCHIVE_OUTPUT_DIRECTORY "${SFXT_PROBE_OUT}/${target}")
    add_dependencies(SfxtTests ${target})
endfunction()
sfxt_probe_dll(SfxtProbeXlive xlive probe_xlive.def)
sfxt_probe_dll(SfxtProbeCompat sfxt_xlive_compat probe_compat.def)
sfxt_probe_dll(SfxtProbeHook SfxtProbeHook probe_hook.def)
# The stand-in game links against the decoy's import library: ordinals only, as SFTK.exe imports xlive.dll.
add_executable(SfxtProbeGame "${SFXT_PROBE_DIR}/probe_game.cxx")
target_link_libraries(SfxtProbeGame PRIVATE SfxtProbeXlive)
set_target_properties(SfxtProbeGame PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${SFXT_PROBE_OUT}/SfxtProbeGame")
add_dependencies(SfxtTests SfxtProbeGame)

set(SFXT_XLIVE_TEST_DEFINES SFXT_XLIVE_DLL="$<TARGET_FILE:xlive>")

sfxt_add_unit_test(NAME SfxtXliveExports LABELS unit SOURCES exports_test.cxx LIBS sfxt_xlive_core STD 17 TIMEOUT 60)
target_include_directories(SfxtXliveExportsTest PRIVATE "${SFXT_XLIVE_DLL_DIR}")
target_compile_definitions(SfxtXliveExportsTest PRIVATE ${SFXT_XLIVE_TEST_DEFINES})
add_dependencies(SfxtXliveExportsTest xlive)

sfxt_add_unit_test(NAME SfxtXliveDll LABELS unit SOURCES dll_test.cxx LIBS sfxt_xlive_core STD 17 TIMEOUT 60)
# The stand-in sidecar (dropin.cmake's SfxtProbeSidecar) names the player.
target_compile_definitions(SfxtXliveDllTest PRIVATE ${SFXT_XLIVE_TEST_DEFINES}
    SFXT_PROBE_COMPAT_DIR="$<TARGET_FILE_DIR:SfxtProbeCompat>" SFXT_PROBE_SIDECAR="$<TARGET_FILE:SfxtProbeSidecar>"
    SFXT_PROBE_SIDECAR_DEP="$<TARGET_FILE:SfxtProbeSidecarDep>")
add_dependencies(SfxtXliveDllTest xlive SfxtProbeCompat SfxtProbeSidecar SfxtProbeSidecarDep)

sfxt_add_unit_test(NAME SfxtXliveRedirect LABELS unit SOURCES redirect_test.cxx "${SFXT_SRC}/XliveRedirect.cxx" STD 17
    TIMEOUT 60)
target_include_directories(SfxtXliveRedirectTest PRIVATE "${SFXT_SRC}" "${DETOURS_INCLUDE_DIR}")
target_link_libraries(SfxtXliveRedirectTest PRIVATE ${LIB_DETOURS})
target_compile_definitions(SfxtXliveRedirectTest PRIVATE ${SFXT_XLIVE_TEST_DEFINES}
    SFXT_PROBE_GAME="$<TARGET_FILE:SfxtProbeGame>" SFXT_PROBE_DECOY="$<TARGET_FILE:SfxtProbeXlive>"
    SFXT_PROBE_COMPAT="$<TARGET_FILE:SfxtProbeCompat>" SFXT_PROBE_HOOK="$<TARGET_FILE:SfxtProbeHook>")
add_dependencies(SfxtXliveRedirectTest xlive SfxtProbeGame SfxtProbeXlive SfxtProbeCompat SfxtProbeHook)
