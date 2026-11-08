# The GGPO mesh impairment test (BUILD_PLAN GG1, TEST_PLAN §3.3): 2-4 real GGPO peers plus spectators in one process
# behind the I7 proxy, with D3's 4-byte input (PadPack.hxx). Label ggpo (D16: impairment); every run binds loopback UDP
# ports and closes some before GGPO rebinds them, hence Ember's loopback_udp_ports lock. Each row stays under 90 s.
sfxt_add_unit_test(NAME SfxtGgpoMesh LABELS ggpo SOURCES ggpo_mesh_impairment_test.cxx
    LIBS ggpo::GGPO ws2_32 winmm nlohmann_json::nlohmann_json STD 17 TIMEOUT 90 LOCKS loopback_udp_ports)
target_include_directories(SfxtGgpoMeshTest PRIVATE "${SFXT_ROOT}/src/sfxt")

#   sfxt_ggpo_mesh(<row> <args...>): registers SfxtGgpo<row> running the mesh test with the arguments.
function(sfxt_ggpo_mesh row)
    add_test(NAME SfxtGgpo${row} COMMAND SfxtGgpoMeshTest ${ARGN})
    set_tests_properties(SfxtGgpo${row} PROPERTIES TIMEOUT 90)
    sf4e_test_locks(SfxtGgpo${row} loopback_udp_ports)
    sfxt_test_labels(SfxtGgpo${row} ggpo)
endfunction()

sfxt_ggpo_mesh(Mesh2 --players 2 --default-link 50,10,1)
sfxt_ggpo_mesh(Mesh3 --players 3 --default-link 40,10,1)
sfxt_ggpo_mesh(Mesh4 --players 4 --default-link 50,10,2)
sfxt_ggpo_mesh(Mesh4Asym --players 4 --link 0-3:120,20,2 --link 3-0:120,20,2)
# TEST_PLAN §4.2's CI cells (one-way ms, jitter ms, loss %), at the default delay 2 unless named. The high rows hold
# frames by design (the delay cap of D20); the exe works out from the links which ones must not.
sfxt_ggpo_mesh(Mesh2Clean --players 2 --default-link 0,0,0)
sfxt_ggpo_mesh(Mesh2Lag100 --players 2 --default-link 100,10,3)
sfxt_ggpo_mesh(Mesh2Lag150 --players 2 --default-link 150,30,5)
sfxt_ggpo_mesh(Mesh2Lag250Delay8 --players 2 --default-link 250,10,1 --delay 8)
sfxt_ggpo_mesh(Mesh2Lag250Delay4 --players 2 --default-link 250,10,1 --delay 4 --expect-held)
sfxt_ggpo_mesh(Mesh3Lag150 --players 3 --default-link 150,30,3)
sfxt_ggpo_mesh(Mesh4Lag150 --players 4 --default-link 150,30,3)
# Spectators are served by player 1 with the players' combined input: 2 x 4 B, and for Mesh4Spect2 4 x 4 B = 16 B,
# the D3 proof that 4 machines fit GGPO's 18-byte spectator frame.
sfxt_ggpo_mesh(Mesh2Spect1 --players 2 --spectators 1 --default-link 50,10,1)
sfxt_ggpo_mesh(Mesh2Spect2 --players 2 --spectators 2 --default-link 50,10,1)
sfxt_ggpo_mesh(Mesh4Spect2 --players 4 --spectators 2 --default-link 50,10,1)
# A 1.5 s outage from player 2 to player 3 (nodes 1 -> 2), 5 s after synchronisation: frames are held, nobody is
# disconnected (the timeout is 10 s), and the digests still match.
sfxt_ggpo_mesh(Mesh4Outage --players 4 --link 1-2:40,0,0,5000+1500)
# The negative control, as Ember's CorruptRestore row: passes only when a restore ran and the digests then differ.
sfxt_ggpo_mesh(Mesh4CorruptRestore --players 4 --default-link 25,0,0 --delay 0 --frames 180 --hold 8 --corrupt-restore)

# The nightly matrix (TEST_PLAN §4.2): 60 cells x N in {2, 3, 4} through scripts/tests/ggpo-matrix.ps1 into
# matrix-results.json. It runs only under scripts\test.ps1 -Full (SFXT_TEST_FULL=1) and skips (77) otherwise.
find_program(SFXT_PWSH NAMES pwsh)
if(SFXT_PWSH)
    add_test(NAME SfxtGgpoMatrix
        COMMAND ${SFXT_PWSH} -NoProfile -ExecutionPolicy Bypass -File "${SFXT_ROOT}/scripts/tests/ggpo-matrix.ps1"
            -Exe $<TARGET_FILE:SfxtGgpoMeshTest> -Out "${CMAKE_CURRENT_BINARY_DIR}/ggpo-matrix/matrix-results.json")
    set_tests_properties(SfxtGgpoMatrix PROPERTIES TIMEOUT 5400 SKIP_RETURN_CODE 77)
    sf4e_test_locks(SfxtGgpoMatrix loopback_udp_ports)
    sfxt_test_labels(SfxtGgpoMatrix ggpo)
else()
    message(STATUS "SfxtGgpoMatrix: pwsh not found, test not registered")
endif()
