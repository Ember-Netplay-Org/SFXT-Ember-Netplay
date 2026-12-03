# DROPIN: SFTK.exe started by itself brings Ember up (src/xlive/dll/DropIn.hxx).
#   SfxtXliveDropIn       unit: ember.ini, the environment the start sets, the import check and the entry-point patch
#                         (src/xlive/dll/DropInCore.cxx), in the test process
#   SfxtXliveDropInStart  unit: Ember's xlive.dll in a made-up drop-in layout started by a stand-in game whose own entry
#                         point checks that the stand-in sidecar loaded first; the launcher's marker, a sidecar of
#                         another version, no Ember folder, Enabled=0 and no ember.ini each leave the sidecar out
#   SfxtDropInInstall     script: scripts/portable/Install-DropIn.ps1 on made-up game folders (tests/portable)
# The probe modules sit in folders of their own (dll.cmake's SFXT_PROBE_OUT), so none is named like a module the tests
# load from the build folder.

# The stand-in game: SfxtProbeGame's import (the decoy's library, ordinals only), its own entry point, no relocation (it
# reads its entry point's bytes from its file).
add_executable(SfxtProbeDropInGame "${SFXT_PROBE_DIR}/probe_dropin_game.cxx")
target_link_libraries(SfxtProbeDropInGame PRIVATE SfxtProbeXlive)
target_link_options(SfxtProbeDropInGame PRIVATE "/ENTRY:ProbeEntry" "/FIXED" "/DYNAMICBASE:NO")
set_target_properties(SfxtProbeDropInGame PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${SFXT_PROBE_OUT}/SfxtProbeDropInGame")
add_dependencies(SfxtTests SfxtProbeDropInGame)

add_library(SfxtProbeSidecarDep SHARED "${SFXT_PROBE_DIR}/probe_sidecar_dep.cxx")
set_target_properties(SfxtProbeSidecarDep PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${SFXT_PROBE_OUT}/SfxtProbeSidecarDep" ARCHIVE_OUTPUT_DIRECTORY "${SFXT_PROBE_OUT}/SfxtProbeSidecarDep")
add_dependencies(SfxtTests SfxtProbeSidecarDep)

#   sfxt_probe_sidecar(<target> <version>): a stand-in SfxtSidecar.dll with that ProductVersion.
function(sfxt_probe_sidecar target version)
    add_library(${target} SHARED "${SFXT_PROBE_DIR}/probe_sidecar.cxx")
    target_link_libraries(${target} PRIVATE SfxtProbeSidecarDep)
    set_target_properties(${target} PROPERTIES OUTPUT_NAME SfxtSidecar
        RUNTIME_OUTPUT_DIRECTORY "${SFXT_PROBE_OUT}/${target}" ARCHIVE_OUTPUT_DIRECTORY "${SFXT_PROBE_OUT}/${target}")
    sfxt_version_resource(${target} "stand-in sidecar" SfxtSidecar.dll VERSION "${version}")
    add_dependencies(SfxtTests ${target})
endfunction()
sfxt_probe_sidecar(SfxtProbeSidecar "${SFXT_EMBER_VERSION}")
sfxt_probe_sidecar(SfxtProbeSidecarOld "0.0.1-probe")

# The install test's stand-in XLiveLessNess xlive.dll: a version resource as the real one's (ProductName XLiveLessNess).
add_library(SfxtProbeXlln SHARED "${SFXT_PROBE_DIR}/probe_sidecar_dep.cxx")
set_target_properties(SfxtProbeXlln PROPERTIES OUTPUT_NAME xlive
    RUNTIME_OUTPUT_DIRECTORY "${SFXT_PROBE_OUT}/SfxtProbeXlln" ARCHIVE_OUTPUT_DIRECTORY "${SFXT_PROBE_OUT}/SfxtProbeXlln")
sfxt_version_resource(SfxtProbeXlln "Games for Windows LiveLessNess. A complete Games For Windows Live (GFWL) rewrite." xlive.dll
    PRODUCT XLiveLessNess VERSION 1.6.2.1)
add_dependencies(SfxtTests SfxtProbeXlln)

sfxt_add_unit_test(NAME SfxtXliveDropIn LABELS unit SOURCES dropin_test.cxx "${SFXT_XLIVE_DLL_DIR}/DropInCore.cxx" STD 17
    TIMEOUT 30)
target_include_directories(SfxtXliveDropInTest PRIVATE "${SFXT_XLIVE_DLL_DIR}" "${SFXT_XLIVE_DIR}/core")   # OneGame.hxx

sfxt_add_unit_test(NAME SfxtXliveDropInStart LABELS unit SOURCES dropin_start_test.cxx STD 17 TIMEOUT 60)
target_compile_definitions(SfxtXliveDropInStartTest PRIVATE SFXT_XLIVE_DLL="$<TARGET_FILE:xlive>"
    SFXT_PROBE_DROPIN_GAME="$<TARGET_FILE:SfxtProbeDropInGame>" SFXT_PROBE_SIDECAR="$<TARGET_FILE:SfxtProbeSidecar>"
    SFXT_PROBE_SIDECAR_OLD="$<TARGET_FILE:SfxtProbeSidecarOld>" SFXT_PROBE_SIDECAR_DEP="$<TARGET_FILE:SfxtProbeSidecarDep>")
add_dependencies(SfxtXliveDropInStartTest xlive SfxtProbeDropInGame SfxtProbeSidecar SfxtProbeSidecarOld SfxtProbeSidecarDep)

find_program(SFXT_PWSH NAMES pwsh)
if(CMAKE_CROSSCOMPILING)
    message(STATUS "SfxtDropInInstall: a cross build, test not registered (the script is for Windows paths and Windows PowerShell)")
elseif(SFXT_PWSH)
    add_test(NAME SfxtDropInInstall
        COMMAND ${SFXT_PWSH} -NoProfile -ExecutionPolicy Bypass -File "${SFXT_TESTS_DIR}/portable/install_dropin_test.ps1"
            -Xlive "$<TARGET_FILE:xlive>" -FakeEmber "$<TARGET_FILE:SfxtProbeSidecar>"
            -FakeEmberOld "$<TARGET_FILE:SfxtProbeSidecarOld>" -FakeXlln "$<TARGET_FILE:SfxtProbeXlln>"
            -Work "${CMAKE_CURRENT_BINARY_DIR}/dropin-install")
    sfxt_test_labels(SfxtDropInInstall script)
    set_tests_properties(SfxtDropInInstall PROPERTIES TIMEOUT 120)
else()
    message(STATUS "SfxtDropInInstall: pwsh not found, test not registered")
endif()
