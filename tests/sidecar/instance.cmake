# SC1: the sidecar's instance rules, on byte arrays and strings (no game). Both link the real Instance.cxx with a
# stand-in for the sidecar's Log (log_stub.cxx), so the patch code under test is the code the game runs.
set(SFXT_SIDECAR_SRC "${SFXT_ROOT}/src/sfxt")
sfxt_add_unit_test(NAME SfxtMultiInstancePatch LABELS unit
    SOURCES multi_instance_test.cxx log_stub.cxx "${SFXT_SIDECAR_SRC}/Instance.cxx" "${SFXT_SIDECAR_SRC}/OnlineBuild.cxx"
    LIBS ws2_32 # Instance.cxx's default-base probe (BindableBase) references winsock
    STD 17 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtSidecarInstance LABELS unit
    SOURCES instance_test.cxx log_stub.cxx "${SFXT_SIDECAR_SRC}/Instance.cxx" "${SFXT_SIDECAR_SRC}/OnlineBuild.cxx"
        "${SFXT_SIDECAR_SRC}/EmberNetClient.cxx" "${SFXT_SIDECAR_SRC}/Hitch.cxx" # EmberNet's calls are timed (HITCH)
    LIBS ws2_32 # the default-base probe test binds a loopback port and runs the real BindableBase against it
    STD 17 TIMEOUT 15)
# OnlineBuild's rows field by name: a column shift in the positional table fails here.
sfxt_add_unit_test(NAME SfxtOnlineBuildRows LABELS unit
    SOURCES online_build_test.cxx "${SFXT_SIDECAR_SRC}/OnlineBuild.cxx"
    STD 17 TIMEOUT 15)
foreach(test SfxtMultiInstancePatch SfxtSidecarInstance SfxtOnlineBuildRows)
    target_include_directories(${test}Test PRIVATE "${SFXT_SIDECAR_SRC}" "${SFXT_ROOT}/src/xlive/include"
        "${SFXT_ROOT}/src/xlive/core")
endforeach()
