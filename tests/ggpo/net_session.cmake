# SC2: the online battle's GGPO session in one process (tests/ggpo/net_session_mesh_test.cxx): 2-4 machines plus
# spectators, each with its own seat and port base, planned over bslots lines (BattleNet), laid out per I4
# (SessionLayout) and opened by the sidecar's own NetSession.cxx, behind a stand-in for the bridges that binds each
# instance's B+10+seat and impairs per I7 (GG1's impair.hxx). Label ggpo (D16); loopback ports, hence the lock.
sfxt_add_unit_test(NAME SfxtNetSessionMesh LABELS ggpo
    SOURCES net_session_mesh_test.cxx "${SFXT_ROOT}/src/sfxt/NetSession.cxx"
    LIBS ggpo::GGPO ws2_32 winmm nlohmann_json::nlohmann_json STD 17 TIMEOUT 90 LOCKS loopback_udp_ports)
target_include_directories(SfxtNetSessionMeshTest PRIVATE "${SFXT_ROOT}/src/sfxt")
target_link_libraries(SfxtNetSessionMeshTest PRIVATE sfxt_ember_headers) # common/SpectatorPolicy.hxx
# The run without arguments (SfxtNetSessionMesh) is 2 machines on clean links.

#   sfxt_net_session_mesh(<row> <args...>): registers SfxtNetSession<row>.
function(sfxt_net_session_mesh row)
    add_test(NAME SfxtNetSession${row} COMMAND SfxtNetSessionMeshTest ${ARGN})
    set_tests_properties(SfxtNetSession${row} PROPERTIES TIMEOUT 90)
    sfxt_test_locks(SfxtNetSession${row} loopback_udp_ports)
    sfxt_test_labels(SfxtNetSession${row} ggpo)
endfunction()

sfxt_net_session_mesh(Mesh2 --machines 2 --default-link 50,10,1 --expect-rollbacks)
sfxt_net_session_mesh(Mesh3 --machines 3 --default-link 40,10,1 --expect-rollbacks)
sfxt_net_session_mesh(Mesh4 --machines 4 --default-link 50,10,2 --expect-rollbacks)
sfxt_net_session_mesh(Mesh4Asym --machines 4 --link 1-2:120,20,2 --link 2-1:120,20,2 --expect-rollbacks)
sfxt_net_session_mesh(Mesh2Spect2 --machines 2 --spectators 2 --default-link 30,5,1)
sfxt_net_session_mesh(Mesh3Spect1 --machines 3 --spectators 1 --default-link 40,10,1 --expect-rollbacks)
sfxt_net_session_mesh(Mesh4Spect2 --machines 4 --spectators 2 --default-link 30,5,1)
# Local pad bits above 16 never reach the simulation: every slot, local ones included, is fed from the synchronised
# input (BUILD_PLAN SC2's high-bit case).
sfxt_net_session_mesh(HighBits --machines 3 --spectators 1 --high-bits --default-link 40,10,0 --expect-rollbacks)
# Peer loss: a fighter (node 2, GGPO player 2) leaves at frame 200 and every other fighter is told that seat's fighter
# is lost; a spectator (node 3) leaves and only the host hears of it, as a spectator, while the battle goes on.
sfxt_net_session_mesh(FighterLost --machines 3 --spectators 1 --drop 2@200 --default-link 20,0,0)
sfxt_net_session_mesh(SpectatorLost --machines 2 --spectators 2 --drop 3@200 --default-link 20,0,0)
# The GGPO host itself (node 1, seat 0, player 1) leaves: the other fighter hears it from GGPO, the spectator, whose
# backend has no disconnect timeout, from the host's silence (NetSession::HostSilence).
sfxt_net_session_mesh(HostLost --machines 2 --spectators 1 --drop 1@200 --default-link 20,0,0)
# TEARDOWN: the battle's end (net::BattleTeardown, I8 bdone). The result is decided at frame 300's state; every node
# stops stepping at 300 + kFinalLag with frame 300 final on the oracle's state, idles until every other member said bdone, and closes with
# no disconnect anywhere and the last stop within 2 s of the first: no member is left holding. The 150,30,3 row is the
# M3 two-PC cell that held the later machine ~10 s. (--legacy-end, run by hand, is the old end and fails.)
sfxt_net_session_mesh(ResultEnd2 --machines 2 --default-link 50,10,1 --result-at 300)
sfxt_net_session_mesh(ResultEnd2Impaired --machines 2 --default-link 150,30,3 --result-at 300 --expect-rollbacks)
sfxt_net_session_mesh(ResultEnd3Spect1 --machines 3 --spectators 1 --default-link 40,10,1 --result-at 300)
sfxt_net_session_mesh(ResultEnd4Spect2 --machines 4 --spectators 2 --default-link 30,5,1 --result-at 300)
# TEARDOWN2 (M3 two-PC cell 150-30-3: the host closed on a 10 s grace from its stop while the guest, behind it, never
# reached its result). The links of that cell and a longer one, 2 and 3 machines plus a spectator; then a member held
# 4 frames before its stop while the others stop: 12 s with its GGPO still idling (past the old grace: every node must
# still close on AllDone, no disconnect), and 6 s silent (no idle: GGPO's interrupted, under its disconnect timeout).
sfxt_net_session_mesh(ResultEnd3Spect1Lag150 --machines 3 --spectators 1 --default-link 150,30,3 --result-at 300 --expect-rollbacks)
sfxt_net_session_mesh(ResultEnd2Lag250 --machines 2 --default-link 250,10,1 --result-at 300 --expect-rollbacks)
sfxt_net_session_mesh(ResultEnd3Spect1Lag250 --machines 3 --spectators 1 --default-link 250,10,1 --result-at 300 --expect-rollbacks)
sfxt_net_session_mesh(ResultEnd2Lag150Held --machines 2 --default-link 150,30,3 --result-at 300 --stall 1@12000 --expect-rollbacks)
sfxt_net_session_mesh(ResultEnd2Lag250Held --machines 2 --default-link 250,10,1 --result-at 300 --stall 0@12000 --expect-rollbacks)
sfxt_net_session_mesh(ResultEnd2Lag150Silent --machines 2 --default-link 150,30,3 --result-at 300 --stall 1@6000s --expect-rollbacks)
sfxt_net_session_mesh(ResultEnd2Lag250Silent --machines 2 --default-link 250,10,1 --result-at 300 --stall 0@6000s --expect-rollbacks)
# A fighter lost before the result is still a fighter lost (the teardown changes nothing before its stop).
sfxt_net_session_mesh(ResultFighterLost --machines 2 --spectators 1 --drop 1@150 --result-at 400 --default-link 20,0,0)
# Mixed builds: one fighter on the old end (--legacy-node, an older sidecar that ignores bdone and steps its outro on
# GGPO), the rest on the teardown. The newer members keep adding zero input past their stop, so the older one steps
# its whole outro (no hold at the prediction limit) and closes at its own end; no node loses a peer before its own end.
# Seat 0's node (the GGPO host) is a newer one in the second row, so it keeps serving the spectator too.
sfxt_net_session_mesh(ResultEndMixed2 --machines 2 --default-link 50,10,1 --result-at 300 --legacy-node 1)
sfxt_net_session_mesh(ResultEndMixed3Spect1 --machines 3 --spectators 1 --default-link 40,10,1 --result-at 300 --legacy-node 0)
# SKEW: staggered starts (the M3 two-PC run 2026-11-09, cell 50-10-1: the guest's FIGHT came first, it ran into the
# prediction limit, held 20 frames and stayed ~3 frames ahead, 6-deep rollbacks against a bound of 5). A fighter steps
# GGPO from its own FIGHT (--start-late: ms after the others) and every fighter runs the sidecar's start gate
# (net::StartGate). From the tick every fighter has stepped a frame they stay within one frame of each other (the test
# steps every node on one clock and runs no pacer, so a rift left at the start stays), and no rollback is deeper than
# TEST_PLAN §4.3's bound for the cell, start included (min(8, L + J - d + 2 + lossBump): 50,10,0 at delay 2 is 4). The
# links are lossless but for the LostFirstInput row below; the lossy rows above keep only GGPO's 8-frame bound. With two
# machines the test also checks, at every gated tick, that FirstInputsIn agrees with GGPO's confirmed frame (a tripwire
# for its reading of the fork's frame advantage).
sfxt_net_session_mesh(StartSkew2 --machines 2 --default-link 50,10,0 --start-late 1@400 --max-skew 1 --max-depth 4 --expect-rollbacks)
sfxt_net_session_mesh(StartSkew2Host --machines 2 --default-link 50,10,0 --start-late 0@400 --max-skew 1 --max-depth 4 --expect-rollbacks)
sfxt_net_session_mesh(StartSkew2Near --machines 2 --default-link 50,10,0 --start-late 1@30 --max-skew 1 --max-depth 4 --expect-rollbacks)
sfxt_net_session_mesh(StartSkew2Lag100 --machines 2 --delay 4 --default-link 100,10,0 --start-late 1@700 --max-skew 1 --max-depth 5 --expect-rollbacks)
sfxt_net_session_mesh(StartSkew3 --machines 3 --default-link 40,10,0 --start-late 2@300 --start-late 0@120 --max-skew 1 --max-depth 4 --expect-rollbacks)
sfxt_net_session_mesh(StartSkew4Spect1 --machines 4 --spectators 1 --default-link 30,5,0 --start-late 3@250 --max-skew 1 --max-depth 3 --expect-rollbacks)
# The old start, for comparison: without the gate the early fighter runs into the prediction limit, holds and stays
# ahead (measured: 7 frames apart, 20 held, 7-deep rollbacks), as in the field run.
sfxt_net_session_mesh(StartSkew2NoGate --machines 2 --default-link 50,10,0 --start-late 1@400 --min-skew 4 --no-start-gate)
# A lost first input (TEST_PLAN §4.3's residual): the first GGPO Input message is dropped in each direction. It arrives
# with the sender's next frame or GGPO's resend, so the machine that waited for it opens about one one-way trip and a
# frame late: within ceil(L * 60 / 1000) + 2 frames (50 ms: 5), and on the inputs, not on the gate's timeout.
sfxt_net_session_mesh(StartSkew2LostFirstInput --machines 2 --default-link 50,10,0 --start-late 1@400 --drop-first-input --max-skew 5 --expect-aligned)
