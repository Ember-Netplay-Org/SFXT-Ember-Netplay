# SFxT native online: automated test plan and harness design

Status: spec (2026-11-08), for `SFXT_ONLINE.md` milestones 1-3 (loopback online, over the bridge,
rollback for 2, 3 and 4 players). Target exe: Community Fix v1.1 `SFTK.exe` sha256 `fc1d9604…`
(retail 1.4 `13d70093…` plus two bytes, §1.1). Addresses are **Community fc1d** VAs (image base
0x400000) unless marked Steam (unpacked `662b50cd`). "Guess" marks anything not verified here.

Three layers, each one a gate for the next:

| Layer | Runs | Needs | Where |
|---|---|---|---|
| L1 unit + impairment | `ctest -L unit`, `-L impair`, `cargo test` | no game, no internet | every push, CI runner `sfxt` |
| L2 e2e on one PC | `scripts/e2e/Invoke-E2e.ps1` (also ctest `-L e2e`) | game install, logged-on desktop | nightly + on demand |
| L3 e2e on two PCs | `scripts/e2e/Invoke-TestPc.ps1` | test PC `fraccie@192.168.0.189` | nightly from the dev PC, on demand |

---

## 1. Facts this plan rests on (verified in this session)

### 1.1 Multi-instance: fc1d already has it

`fc1d9604` is `13d70093` with exactly **two** bytes changed (full byte compare of
`SFTK.exe.before-no-xlln` (13d7) against `SFTK.exe` (fc1d) in the game folder; the folder's
`SFTK.no-xlln.patch.json` says the same):

| File offset | VA (fc1d = 13d7) | 13d7 | fc1d | What |
|---|---|---|---|---|
| 0x16BA59 | **0x56C659** | `75` jnz | `eb` jmp | single-instance check (XLLN quick patch) |
| 0x42249D | 0x82309D | `74` | `eb` | spectator input frames from round 2 (TRACE_SPEC §4) |

The check, fc1d (capstone; IAT names resolved from the import table):

```
0056c640  push 0 / push 0 / push esi
0056c644  call [CreateMutexW]          ; IAT 0xCF61BC
0056c64a  test eax,eax ; je 0x56c685
0056c64e  call [GetLastError]          ; IAT 0xCF61C4
0056c654  cmp  eax,0xB7                ; ERROR_ALREADY_EXISTS
0056c659  jmp  0x56c6a1                ; 13d7: jnz 0x56c6a1  (75 46)
0056c65b  push 0 / push esi ; call [FindWindowW]   ; 0xCF6308
          IsIconic (0xCF6320) -> ShowWindow(h,9) (0xCF62C8) -> [0xCF630C] (SetForegroundWindow, guess)
0056c685  mov  eax,0xFFFF0000          ; quit: the first instance is brought to front
```

Steam unpacked 662b50cd: the same check at file 0x16BF09 / **VA 0x56CB09** (`75`, unpatched,
found by the masked pattern `85 c0 74 ? ff15 ???? 3d b7000000 [75|eb] ? 6a00 56 ff15`). The
packed Steam exe (`e1b987b6`) is SteamStub-encrypted; a DllMain-time patch would be undone
by the stub, so Steam is out of scope for multi-instance.

**Decision:** nothing to patch on the target. The sidecar still checks it (DllMain runs
before the exe entry point because Detours puts the sidecar in the import table):
`DetectBuild()` matches 13d7 and fc1d alike (same link time), so read VA 0x56C659 after
checking `3d b7 00 00 00` at 0x56C654: `eb` → log `sidecar: multi-instance: built in`;
`75` → VirtualProtect, write `eb`, log `…: patched (13d7)`; anything else → log `…: unknown
bytes, not patched` and the e2e preflight fails. Pure function `MultiInstanceState(bytes)` is
unit-tested (`SfxtMultiInstancePatch`, §3.4).

### 1.2 What two instances on one PC collide on today

| Shared thing | Where | Fix (required for L2) |
|---|---|---|
| `%APPDATA%\sfxt\sfxt.log` (+ `sfxt.prev.log` rotation) | `Sidecar.cxx` `OpenLog` l.67 | **`SFXT_DATA_DIR`** (default `%APPDATA%\sfxt`) for log, press file, state dumps, reports, launcher log, xlive log and profile. Interim without code: give each instance its own `APPDATA` in its environment (every path uses `GetEnvironmentVariable("APPDATA")`). |
| `%APPDATA%\sfxt\press.txt` | `Match.cxx` l.453 | same |
| `SfxtSidecar.run.dll` copied beside the launcher | `Launcher.cxx` l.131 | one bin folder per instance (§5.2) |
| `sfxt.env` beside the launcher | `Launcher.cxx` l.149 | per-instance bin folder: the harness writes each instance's env here (no code change) |
| XUID / gamertag | Ember `xlive.dll` | `SFXT_INSTANCE=<n>` → gamertag `E2E-<n>`, XUID `0x0009_0000_E2E0_000n` (guess at a format; anything unique and stable) |
| real UDP/TCP ports | `xlive.dll`, bridge | the game's virtual ports 1000/1001/1002 must never be bound as real ports; each bridge gets a port base `17000 + 100*n` |
| game save / profile data | XLive content/profile calls | under `SFXT_DATA_DIR\profile` |

### 1.3 GGPO limits for 3-4 players

`ggponet.h`: `GGPO_MAX_PLAYERS 4`, `GGPO_MAX_PREDICTION_FRAMES 8`, `GGPO_MAX_SPECTATORS 32`.
`game_input.h`: `GAMEINPUT_MAX_BYTES 9`, `GAMEINPUT_MAX_PLAYERS 2`, so the combined input a host
forwards to spectators is at most 18 bytes. The sidecar uses `sizeof(DWORD)` per player
(`Sidecar.cxx` l.1475, l.2198): 4 players x 4 = 16 bytes fits. **Decision:**
`static_assert(kPlayers * sizeof(DWORD) <= 18)` and the mesh test (§3.3) runs at that size.

### 1.4 Delay today

`Sidecar.cxx` l.2221: delay = `SFXT_DELAY`, else the room's, else
`clamp(1 + (medianRTT + 16) / 34, 2, 4)`. GGPO stalls when a peer's input arrives later than
`d + 8` frames, so with the cap of 4, any link worse than about **200 ms one-way** holds frames
by design. The matrix (§4) runs the high rows both with auto delay (expected: held frames,
no desync) and with a fixed `SFXT_DELAY`.

On the native online path (DELAY, 2026-11-09) `medianRTT` is the worst other fighter's median round
trip as the bridges probe it through the impaired path (BUILD_PLAN I3 PROBE, told as the I2 MEMBER rtt), over the
samples since the battle began: so the impaired rows choose 4 (e.g. 50 ms + 10 jitter one way:
about 110 ms round trip → 4), not 2, and `net: 15 s: ping a..b` shows that round trip.

### 1.5 Log lines that exist and are kept stable (the e2e verdict parses them)

| Line (Sidecar.cxx) | Meaning |
|---|---|
| `sidecar: SFxT Ember <ver>, <build> build` | sidecar up, build detected |
| `net: final frame <F> checksum <C> (<n> rollbacks)` l.1140 | every 10th frame, once no rollback can reach it (the legacy pair before I8) |
| `net: final sum <key> <F> <C> (<n> rollbacks)` | the same, as I8's `sum` line went out (M3 and on); taken on the Fight scene's frames only |
| `scene: frame <F> -> <class> (...)` | a scene change at GGPO frame F (a later line at a lower F follows a rollback); the verdict counts the Fight frames from these |
| `DESYNC: battle <b> frame <F>: mine <C>, theirs <C> …` l.1117 | live check failed |
| `ggpo: CHECKSUM MISMATCH …` l.1275 | GGPO's own check failed |
| `net: 15 s: ping a..b ms, delay d, R rollbacks (deepest D), F frames replayed, H held, slowest frame X ms, rift r` l.1174 | per-window counters |
| `net: holding frame, ggpo code …` l.1579 | stall |
| `net: start gate open after <ms> ms, <n> frames held (one way <ms> ms, every first input in\|timed out)` | an online fighter's second GGPO frame, stepped with the other fighters' (SKEW, §4.3); its frames are not `held` |
| `ggpo: event <code>` l.1444 | GGPO events (disconnect = 6/7/8 etc.) |
| `match: test press <mask>` l.465 | a press-file press was taken |

---

## 2. Ember tests: inventory and what to do with each

Ember tests live in `ember/src/tests`; registered in `ember/CMakeLists.txt` with
`sf4e_add_unit_test` (`ember/cmake/sf4e_tests.cmake` l.39: one exe `<NAME>Test`, `add_test(NAME
<NAME>)`, optional `LIBS STD TIMEOUT SKIP_RETURN_CODE LOCKS`; LOCKS must be one of
`loopback_udp_ports ember_processes ember_runtime`). All are inside `if(BUILD_TESTING)`, which
`scripts/build.ps1` turns off.

| Ember test | What it does | For SFxT |
|---|---|---|
| `ggpo_delay_rollback_test.cxx` (+ ctest `GgpoDelayRollback{ZeroZero,ZeroOne,FiveZero,CorruptRestore}`) | 2 real GGPO peers in one process, a single-threaded proxy pumped between 60 Hz ticks; args P1 delay, P2 delay, one-way ms, jitter ms, drop-every-N, frames, hold, corrupt-restore; FNV digest vs an oracle; JSON line out; corrupt control passes only if a restore ran and digests then differ | **Register as is** (`SfxtGgpoDelayRollback*`, same args) and **generalise** to N peers + spectators + per-link loss (`SfxtGgpoMesh`, §3.3) |
| `ggpo_{udp_validation,confirmed_frame,pending_output,input_gap,disconnect_before_input,outage_tolerance,sync_retry,spectator_backlog,spectator_capacity,spectator_handle_control,input_bits}_test.cxx` | regression tests of the 14-patch GGPO fork SFxT also builds | **Register as is** under `SfxtGgpo*` names: cheap guard that the overlay port SFxT links behaves as Ember's |
| `pacing_controller_test.cxx`, `input_delay_test.cxx`, `auto_delay_check_test.cxx`, `degraded-connection/policies_test.cxx` | pacing (rift, dead zone, stall hold), delay choice, input repair | register as is (header-only, sidecar uses `sf4e__PacingController.hxx`); add `SfxtPacingWorstRift` for 3-4 peers |
| `rollback_diagnostics_test.cxx`, `state_hash_test.cxx` | diagnostics/hash helpers | as is if the sidecar adopts them (SFXT_ONLINE.md reuse map "A") |
| `iroh_{room,game,recovery,authorized_match}_integration_test.cxx`, `iroh_integration_fixture.hxx` | Ember's helper (`sf4-net`) rooms; LocalUdp pairs exchanging 1 KiB datagrams through the helper; `--relay-only` variants | **pattern only** (sfxt-bridge is a different program): `rust/sfxt-bridge/tests/star.rs` and `game_sockets.rs` (§3.2), each with a relay-only variant labelled `network` |
| `scripts/test-current-network.ps1` | explicit public-network acceptance: plan of cases x routes (default, relay), per-case log, `network-provenance.json` (source fingerprint), `artifacts.json` (sha256 of binaries, re-checked after each case), `results.json` | **copy the receipt format** for `scripts/test-network.ps1` (bridge over real Iroh) and for every e2e run (§5.8) |
| `soak/` (`soak_verdict.{hxx,cxx}` + `soak_verdict_test.cxx`, member/room workload) | long public-room runs; the verdict is a pure function of counters with `Limits` | **pattern**: the e2e verdict is a pure function of parsed logs, unit-tested on fixture logs (`SfxtE2eVerdict`, §5.7). A soak (`-Matches 50`) reuses Invoke-E2e |
| `ui_render_test.cxx`, `v2_layout_test.cxx` | render the real UI into a hidden DX9 surface; V2 layout rules | `V2Layout` as is (sidecar links `sf4e_ui`). UiRender is SF4-shell specific: SFxT's equivalent is `SfxtUiLab --shot <dir>` (exists), registered as `SfxtUiLabShots` (exit code + expected file count) for milestone 4 |
| `test_support.hxx` | `CHECK(c)` exits 1 | include from `${CMAKE_SOURCE_DIR}/src/tests` |

---

## 3. Layer 1: unit and impairment tests (no game)

### 3.1 Build and ctest hook

`ember/CMakeLists.txt` l.12-13 includes CTest and `sf4e_tests.cmake` unconditionally; l.993
`add_subdirectory("${SFXT_SOURCE_DIR}" sfxt)`. `sf4e_add_unit_test` resolves relative SOURCES
against `CMAKE_CURRENT_SOURCE_DIR`, i.e. the sfxt checkout: it works unchanged from there.

To avoid building Ember's ~200 tests (SDL3, Discord, helper…), SFxT gets its own switch, and
calls `enable_testing()` in its own directory so `ctest --test-dir out\sfxt` sees only SFxT:

```cmake
# sfxt/CMakeLists.txt (end)
option(SFXT_BUILD_TESTS "SFxT's tests (tests/), without Ember's" ${BUILD_TESTING})
if(SFXT_BUILD_TESTS)
    enable_testing()            # CTestTestfile in out/sfxt: ctest --test-dir out/sfxt
    add_subdirectory(tests)     # sfxt/tests/CMakeLists.txt
endif()
```

```cmake
# sfxt/tests/CMakeLists.txt (sketch; SOURCES are relative to tests/, SFXT_SOURCE_DIR is Ember's cache variable)
set(EMBER_TESTS "${CMAKE_SOURCE_DIR}/src/tests")
function(sfxt_labels test)  # LABELS unit|impair|network|e2e
    set_tests_properties(${test} PROPERTIES LABELS "${ARGN}")
endfunction()
sf4e_add_unit_test(NAME SfxtXliveSession SOURCES xlive/xlive_session_test.cxx LIBS sfxt_xlive_core STD 17 TIMEOUT 15)
...
sf4e_add_unit_test(NAME SfxtGgpoDelayRollback SOURCES "${EMBER_TESTS}/ggpo_delay_rollback_test.cxx"
    LIBS ggpo::GGPO ws2_32 winmm STD 17 TIMEOUT 50 LOCKS loopback_udp_ports)
add_test(NAME SfxtGgpoDelayRollbackZeroOne COMMAND SfxtGgpoDelayRollbackTest 0 1 40 30 17 300 1)
sf4e_add_unit_test(NAME SfxtGgpoMesh SOURCES ggpo/ggpo_mesh_impairment_test.cxx LIBS ggpo::GGPO ws2_32 winmm STD 17
    TIMEOUT 90 LOCKS loopback_udp_ports)
add_test(NAME SfxtGgpoMesh4Asym COMMAND SfxtGgpoMeshTest --players 4 --link 0-3:120,20,2 --frames 900)
find_program(CARGO cargo HINTS "$ENV{USERPROFILE}/.cargo/bin")
add_test(NAME SfxtBridgeCargo COMMAND "${CARGO}" test --release --manifest-path "${SFXT_SOURCE_DIR}/rust/sfxt-bridge/Cargo.toml"
    --target-dir "${CMAKE_BINARY_DIR}/bridge")
add_test(NAME SfxtE2eTwoLoopback COMMAND pwsh -NoProfile -File "${SFXT_SOURCE_DIR}/scripts/e2e/Invoke-E2e.ps1" -Scenario two-loopback -Build "${CMAKE_BINARY_DIR}")
set_tests_properties(SfxtE2eTwoLoopback PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900 RESOURCE_LOCK sfxt_game)  # 77: no game dir / no desktop
```

`RESOURCE_LOCK sfxt_game` is set directly (not through `sf4e_test_locks`, whose list is
Ember's and would need an Ember change). All tests named `Sfxt*`, labelled.

`scripts/test.ps1 [-Label unit|impair|network|e2e|all] [-Full]`: configures `out` as
`build.ps1` does but with `-DSFXT_BUILD_TESTS=ON` (keeps `BUILD_TESTING=OFF`), builds
`SfxtSidecar SfxtLauncher` + the test targets + `xlive`, builds the bridge, runs
`ctest --test-dir out\sfxt -L <label> --output-on-failure -j 4`, writes `out\test-results\<stamp>\`.
CI (`.github/workflows/ci.yml`): new step `./scripts/test.ps1 -Label unit,impair` after Build.

### 3.2 Bridge (Rust)

Prerequisite refactor (forced by testing): `main.rs` becomes thin; `src/lib.rs` exports
`route` (member table, pair/mesh routing, per-member ports), `impair` (§4.1), `frame` (the
datagram tag: `[u8 kind][u8 from][u8 to][u16 vport]` for game sockets vs. GGPO; guess at the
layout, owned by the transport spec), and `local` mode.

**Local mode (no internet, needed for CI):** `sfxt-bridge host <port> --local` builds the Iroh
endpoint without relays or discovery and prints `TICKET <node-id> <ip:port,…>` (its direct
addresses); `join <ticket> <port> --local` dials them directly on 127.0.0.1. The iroh 1.1
builder calls for this are a guess to check (relay mode disabled, no address lookup). If Iroh
cannot do it cleanly, a `--link udp` test transport with the same framing over plain loopback
UDP is the fallback; the Iroh path then stays covered by the `network` label.

Unit tests (`cargo test`, in-process):

| File | Cases |
|---|---|
| `src/route.rs` `#[cfg(test)]` | ids 1..=3 lowest free; `!pair a b` both ways, unpaired drops; mesh routing for 4 members (every ordered pair, through the host); a member leaving clears its routes; rejoin reuses the id with a new incarnation, stale datagrams of the old connection dropped |
| `src/impair.rs` | same seed → same drop/delay sequence (golden vector shared with the C++ proxy, §4.1); loss rate within ±0.5 % over 100 k packets; jitter reorders; zero config is a pass-through; outage window drops everything in it |
| `src/frame.rs` | encode/decode, rejects short/unknown kinds, max size 1200 B (QUIC datagram budget; guess) |

Integration tests (`rust/sfxt-bridge/tests/*.rs`, spawn `env!("CARGO_BIN_EXE_sfxt-bridge")`,
all `--local`):

- `star.rs`: the port of this session's `bridge-star3.ps1` (scratchpad): one host on 17000 and
  four guests on 17101..17104; asserts JOINED 1..3, each `hello <port>` arrives as
  `PEER <id> hello <port>`, the fourth gets `FULL`, `@2 line` reaches only guest 2, a plain
  line reaches all; with `!pair 1 2` guest 1's UDP reaches guest 2 through the host and back,
  guest 3 reaches no one; `!pair 0 3` host game ↔ guest 3; guest 2's stdin closing gives
  `LEFT 2`, a late joiner gets id 2; the host closing stdin ends every guest within 15 s.
- `game_sockets.rs` (milestone 2): 4 members, each with fake "game" UDP sockets for vports
  1000 and 1002 and a stream for TCP 1000; every member sends 60 datagrams/s to every other
  for 10 s; asserts per-pair delivery ≥ 99.9 % (no impairment), payload and source tag intact,
  stream bytes in order with none lost, ≤ 5 ms added latency p99 on loopback.
- `ggpo_mesh.rs` (milestone 3): per-remote-member GGPO ports (`base + member`) carry a 4-peer
  mesh; with `--impair delay=100` measured one-way delay is 100 ±5 ms per hop direction.
- `impair_e2e.rs`: `--impair delay=50,jitter=10,loss=0.03,seed=7` measured through the real
  binary matches the model (mean delay ±5 ms, loss ±1 %), and the exit line
  `STATS sent <n> dropped <n> delayed_ms_mean <x>` is printed (the e2e verdict reads it).

`scripts/tests/bridge-star-public.ps1`: the PowerShell star test, unchanged in spirit, over
real Iroh (default and `--relay-only` routes), label `network`, manual; receipt as
`test-current-network.ps1`.

### 3.3 GGPO mesh impairment test (2/3/4 players + spectators, one process)

`tests/ggpo/ggpo_mesh_impairment_test.cxx` → `SfxtGgpoMeshTest.exe`. Real GGPO, synthetic state
(as Ember's: it does not touch the game).

```
SfxtGgpoMeshTest --players N(2..4) [--spectators S(0..2)] [--delay d0,d1,..] 
                 [--default-link oneway,jitter,loss%] [--link i-j:oneway,jitter,loss%[,outage_at_ms+len_ms]]...
                 [--drop-every K] [--frames F=600] [--hold H=4] [--seed X] [--corrupt-restore]
                 [--expect-held] [--json <file>]
```

- **Topology**: one non-blocking proxy socket per ordered pair (i→j), 12 for 4 players. Peer
  i adds remote player j at `127.0.0.1:proxy[i][j]`; a packet from i arriving there is
  impaired with link (i,j)'s parameters and sent to peer j **from** `proxy[j][i]`, so j sees it
  from the address it configured for i (GGPO matches endpoints by address). Links are
  directional (asymmetric allowed). Spectators: peer 0 adds `GGPO_PLAYERTYPE_SPECTATOR`
  players; each spectator `ggpo_start_spectating(…, N, 4, port, host, proxy port)`.
- **Session**: `ggpo_start_session(&s, &cb, "mesh", N, sizeof(uint32_t), port)`, local player
  `player_num = i+1`, `ggpo_set_frame_delay(local, d_i)`, disconnect timeout/notify as the
  sidecar sets them (Ember: `GgpoDisconnectTolerance`, 8 s).
- **Inputs/oracle**: input of player k at frame f = `Input(f, k, hold)` (32-bit, all bits
  used); state digest FNV over `frame` and the N inputs; oracle replays
  `f < d_k ? 0 : Input(f - d_k, k, hold)`. Spectators must end on the oracle digest too.
- **Loop**: 60 Hz, peers polled in rotating order each tick (as Ember's), proxy pumped between.
  Single thread, `timeBeginPeriod(1)`.
- **Measured per peer**: loads, replayed frames, max rollback depth, prediction-threshold
  stalls, frame-zero loads, events (any `DISCONNECTED_FROM_PEER` fails unless `--expect-…`),
  `ggpo_get_network_stats` (ping, kbps, local/remote frames behind) every second.
- **Pass** (exit 0): all peers reached F, all confirmed ≥ F-1, all digests = oracle; max
  depth ≤ bound (§4.3); stalls ≤ bound (§4.3) unless `--expect-held`; when any link is
  impaired with one-way+jitter > delay, at least one load happened (a run that never rolled
  back proves nothing); `--corrupt-restore` inverts as Ember's control. JSON: Ember's fields
  plus `players`, `links[]`, `spectators[]`, `bound_depth`, `bound_stalls`.

CTest entries (label `impair`, each ≤ 90 s): the 4 Ember rows ported 1:1; `Mesh3`
(`--players 3 --default-link 40,10,1`), `Mesh4` (`--players 4 --default-link 50,10,2`),
`Mesh4Asym` (`--link 0-3:120,20,2 --link 3-0:120,20,2`), `Mesh2Spect1`, `Mesh2Spect2`,
`Mesh4Outage` (`--link 1-2:40,0,0,5000+1500`: no disconnect, held frames allowed, no desync),
`Mesh4CorruptRestore`. `-Full` (nightly) runs the whole matrix of §4.2 for N = 2, 3, 4:
`scripts/tests/ggpo-matrix.ps1` loops the exe and writes `matrix-results.json`.

### 3.4 xlive.dll unit tests

Forced structure: the DLL is `xlive` = ordinal exports (a `.def` with the 114 ordinals of
`xlive-ordinals.txt`: the first 113 lines + 8 `XSocketGetSockOpt` from the tail) over a static
`sfxt_xlive_core` (no Win32 GUI, no game): `Session`, `AddressBook` (XNADDR↔IN_ADDR),
`SocketTable`, `Overlapped`, `Notify`, behind an `ITransport` (send datagram / stream bytes to
member, member joined/left, clock). Tests use `FakeTransport` (in-memory, N members, scriptable
loss/delay, manual clock) in `tests/xlive/fake_transport.hxx`.

| ctest | Cases (from TRACE_SPEC.md §2-§4) |
|---|---|
| `SfxtXliveExports` | `LoadLibrary(out\…\xlive.dll)`; `GetProcAddress(MAKEINTRESOURCE(ord))` non-null for all 114; no extra unnamed ordinals; no forwarders (COMPAT: Ember answers the offline ordinals itself, each popping its arguments); `SfxtXliveCompatDiff` (DEV) compares them with the old stub |
| `SfxtXliveSession` | Create(flags 0x2F, 5 public, 1 private) → JoinLocal(private) → Modify(same flags) → Start → (End) → Modify → Start, **6 starts on one handle** without an explicit End (the trace never logged one: tolerate, log once); JoinRemote public/private decrement the right pool; the 7th member → full error (exact HRESULT: open); LeaveRemote frees a slot; Delete closes; calls on a deleted session fail; XNKID unique per session, stable for its life; XSessionSearchEx / XEnumerate return the room's session with the host's XNADDR and free slots |
| `SfxtXliveAddress` | XNetGetTitleXnAddr stable and returns `XNET_GET_XNADDR_ETHERNET`-style flags (exact flags: open); member m's IN_ADDR is **the same on every peer** (the game puts IN_ADDRs in its payloads: the 1002 ping echoes `<our IN_ADDR>`); XnAddr↔InAddr round-trip; unknown → error; XNetUnregisterInAddr; a member that rejoins gets a **new** IN_ADDR and the old one stops routing (sokiee's 3 instance ids) |
| `SfxtXliveSockets` | VDP = type 2 / proto 17 socket bound to 1000 and 1002; UDP SO_BROADCAST on 1001; TCP listen/accept on 1000; sendto(member:1000) arrives on that member's socket bound to 1000 with source `<sender IN_ADDR>:1000`; VDP leading u16 game-data length checked; non-blocking recv → `WSAEWOULDBLOCK` through XSocketWSAGetLastError; FIONBIO, TCP_NODELAY accepted; XSocketSelect/XWSAFDIsSet readiness for read/write; TCP: guest connect → host Accept returns a socket, GetPeerName = guest's IN_ADDR and an ephemeral port, then the 281-byte join request arrives whole even when the fake transport splits it, ordered with no loss under 5 % datagram loss (reliable channel), a member leaving gives `WSAECONNRESET` on recv ("TCP lost connection"), close sends the peer an orderly end |
| `SfxtXliveOverlapped` | every async call with an XOVERLAPPED returns `ERROR_IO_PENDING`, then completes: `InternalLow` = result, `InternalHigh` = bytes/items, `dwExtendedError`, `hEvent` signalled, `pCompletionRoutine` called once; XGetOverlappedResult wait/no-wait; XCancelOverlapped; synchronous (NULL) form returns directly; completion is delivered on the next pump (not from inside the transport thread) |
| `SfxtXliveQos` | XNetQosListen on the host; XNetQosLookup from a guest completes with `cxnqosPending` 0 and an RTT from the fake clock; XNetQosRelease |
| `SfxtXliveNotify` | listener gets SIGNINCHANGED (0x0A) and LIVE_CONNECTIONCHANGED (0x02000001) once after init (TRACE_SPEC §2.1); XUserGetSigninState/XUID/Name return the instance identity (`SFXT_INSTANCE`) |
| `SfxtXliveTraceReplay` | replays the host call order of TRACE_SPEC §2 (bring-up → host → 7 joins → 6 starts → peer drop → quit) and a guest order (open: no guest trace yet; written from the client calls as designed) against a 3-member FakeTransport; asserts no call failed that succeeded under XLLN |

### 3.5 Sidecar logic tests (pure functions pulled out of Sidecar.cxx)

| ctest | What |
|---|---|
| `SfxtMultiInstancePatch` | `MultiInstanceState(bytes at 0x56C654..0x56C65A)` → built-in / patch / unknown, over fc1d, 13d7 and garbage bytes |
| `SfxtDesyncSums` | the `sum <battle> <frame> <checksum>` exchange for 2-4 members (+ spectators): a checksum is final after `kFinalLag` (12), compared with every peer's, first mismatch reported once per battle, sums from an old battle ignored, a member that leaves mid-battle does not block the others |
| `SfxtDelayChoice` | delay from pings for 2-4 peers (worst link), `SFXT_DELAY` override, the cap (today 4) |
| `SfxtPacingWorstRift` | with 3 remote rifts the pacer follows the most-behind one; resets on a member leaving |
| `SfxtStartGate` | the online battle's start gate (`net/StartGate.hxx`, SKEW): the second frame waits for every remote fighter's first input and one one-way trip; two machines whose FIGHT comes 0 to 2000 ms apart at 0 to 150 ms one way step within one frame of each other (without the gate: 3 or more apart); the timeout and the capped ping. Its GGPO rows are `SfxtNetSessionStartSkew*` (staggered starts on real sessions: ≤ 1 frame apart, depth within the cell's bound from frame 0; `…NoGate` shows the old start ≥ 4 frames apart; `…LostFirstInput` drops the first input each way: ≤ ceil(L·60/1000) + 2 frames apart, opened on the inputs) |
| `SfxtFrameProfile` | HITCH: a battle frame's parts count only their own time (a resim inside ggpo_idle is the resim's), a part open across the update's end splits there, a new System starts with no frame, the slow-frame gate (20, then one per period), the `hitch:` line (BUILD_PLAN I10) |
| `SfxtAsyncWriter` | HITCH: the log's writer thread: a stuck sink holds no caller, a full queue refuses and counts, a broken sink drops the rest, Drain on the caller's thread keeps the order with the thread's writes, jobs run once and after their bytes, Drain on the writer's own thread gives up instead of deadlocking |
| `SfxtVerdictParse` | §5.7's log parser on fixture logs |

---

## 4. Impairment model, delay matrix, pass criteria

### 4.1 One model, two implementations

Used by the C++ proxy (`tests/ggpo/impair.hxx`) and the Rust bridge (`src/impair.rs`), with a
shared golden vector test (`tests/data/impair-golden.json`: seed, config, 1000 packet
decisions) so both agree bit for bit.

```
config: delay_ms, jitter_ms, loss (0..1), seed, drop_every (0=off), outage [{at_ms, len_ms}],
        burst (optional Gilbert: p_good_bad, p_bad_good, loss_bad)
per packet n on link L:
  r = splitmix64(seed ^ (L << 32) ^ n)
  drop if armed and (drop_every and (n + 7*L) % drop_every == 0  or  u01(r) < loss  or  in outage)
  due = now + delay_ms + floor(u01(splitmix64(r)) * (jitter_ms + 1))   # may reorder
```

"armed" starts after synchronisation in the GGPO test (as Ember's) and after a member's first
battle frame in the bridge, so lobby/handshake are not what is measured. Applied per sender
(egress) and per link: `SFXT_BRIDGE_IMPAIR="delay=100,jitter=10,loss=0.02,seed=3"` (the sidecar
passes it to the bridge it starts), or per target member `"to=2:delay=…;to=3:…"`.
Reliable streams (the game's TCP) get the delay and jitter, never loss (QUIC hides loss; model
it as `+RTT` extra delay on a lost-would-be packet, guess at fidelity).

### 4.2 Matrix

One-way delay per direction (RTT = 2x): **0, 50, 100, 150, 250 ms**; jitter **0, 10, 30 ms**;
loss **0, 1, 3, 5 %**. Frames at 60 Hz: L = ceil(oneway / 16.67) = 0, 3, 6, 9, 15.

| Where | Cells |
|---|---|
| CI `impair` (each push) | (0,0,0) (50,10,1) (100,10,3) (150,30,5) (250,10,1)+`--delay 8,8` (250,10,1) auto-like `--delay 4,4 --expect-held`, for N=2; (50,10,1) and (150,30,3) for N=3 and N=4; Ember's 4 rows |
| nightly `impair -Full` | 5 x 3 x 4 = 60 cells x N∈{2,3,4} = 180 runs of 600 frames (~25 min) |
| L2 e2e (one PC) | per player count: (0,0,0), (50,10,1), (100,10,3), (150,30,3), (250,10,1) with auto delay, (250,10,1) with `SFXT_DELAY=8`, plus asymmetric (one member 150 ms, the others 0) |
| L3 e2e (two PCs) | real LAN (≈0.3 ms) unimpaired, then (100,10,3) and (150,30,5) on top, and `--relay-only` real internet path unimpaired |

### 4.3 Pass criteria (all layers)

Let `L = ceil(max one-way over this peer's links / 16.67)`, `J = ceil(jitter / 16.67)`, `d` = the
peer's frame delay, `lossBump = 1 if loss > 0 else 0`.

| Criterion | Bound |
|---|---|
| Desync | **zero**: no `DESYNC:`, no `ggpo: CHECKSUM MISMATCH`; offline, every frame whose `net: final sum` (or `net: final frame`) checksum appears in ≥ 2 logs has one value; ≥ 95 % of the battle's Fight-scene frames/10 (from its `scene:` lines; all frames/10 without them) have a final checksum in every fighting peer's log (a battle with no such frame fails, unless a drop cut it: drop scenario or GGPO disconnect, then info); spectators' checksums equal the players' |
| Completion | every instance logs the match over (§5.6) for every match; same winner and round score in every log; wall time ≤ 1.5x the unimpaired run's (≤ 2.5x when `held` is expected) |
| Rollback depth | max `deepest` ≤ min(8, max(0, L + J − d) + 2 + lossBump), over the whole battle, its first frames included (see the start below) |
| Rollback exercised | if L + J > d: total rollbacks > 0 (else the run is invalid, not passed); info instead when every such battle's measured worst ping (`netplay: online battle <n>: ... worst ping`, `net: 15 s: ping a..b ms`) is within d one way, ceil(ping / 2 / 16.7 ms) <= d: GGPO's auto delay covers the link and 0 rollbacks is right (E2E-QUICK) |
| Held frames (stalls) | if L + J ≤ d + 6: held ≤ 0.5 % of battle frames after the first 120 battle frames; else "expect held": held > 0 allowed, no `DISCONNECTED` event, completion bound above |
| Refused rollbacks | 0 (`g_netRefused`; guess: treat any as a correctness hole until shown otherwise) |
| Disconnects | none, except in the disconnect scenarios, where the remaining members must return to the lobby (xlive log `XSessionModify` after the drop) and keep playing |
| Process health | no crash (`*.dmp` in the data dir, Sentry event, exit before the end); slowest frame > 50 ms outside loading is a warning, not a failure (4 instances share one GPU) |
| Bridge | `STATS` measured delay/loss within the model's ±10 % (impaired runs only), proving the shim really ran |

**The battle's start (decision, SKEW, 2026-11-09).** The first 120 battle frames are **not** exempt from the depth bound.
The two-PC M3 run (cell 50-10-1) broke it only there: each machine steps GGPO from its own FIGHT, the guest's came
first, it ran into the prediction limit, held 20 frames and stayed ~3 frames ahead (`timesync, 3 frames ahead at frame
23`), which gave 6-deep rollbacks against a bound of 5 in the first 15 s, and 4 or less after. That rift is a defect,
not noise: an exemption would hide it, and players feel it as the first exchanges of every battle popping. It is fixed at the
source instead: every fighter holds its second GGPO frame (the start gate, `net/StartGate.hxx`) until every remote
fighter's first input has arrived and one one-way trip (half GGPO's worst round trip) has passed since its own first
frame, so the last machine to reach FIGHT waits one trip and the others open as its first input lands: all step the
second frame together (`SfxtNetSessionStartSkew*`: ≤ 1 frame apart, depth within the cell's bound from frame 0).
The gate's wait is not counted as `held` (no input is refused; it is logged as `net: start gate open …`), and the held
criterion keeps its 120-frame grace for the prediction holds of the first round trips. Known residual: a fighter's
first input lost on the way arrives with its next frame's, so the machine waiting for it opens up to a one-way trip and
a frame late; the pacer repays that rift (at 1 % loss, about one two-machine start in fifty). If an e2e cell still breaks the bound at the start,
that is a finding, not an exemption.

---

## 5. Layer 2: end-to-end on one PC

### 5.1 Scenarios

Every online battle runs on GGPO rollback on the game's online battle hooks (the director override, BUILD_PLAN SC2;
ROLLBACK-ONLY, 2026-11-09): there is no native-netcode scenario and no switch. A battle whose rollback session cannot
open is cancelled for every member (`bcancel`) and back to the lobby, which fails the verdict (`battle <n> cancelled`).
M1 is room -> Endless lobby -> a rollback battle. The scenario names below are matrix.json's.

| Id | Milestone | Members | What |
|---|---|---|---|
| `two-hub` | 1 | 2 | the hub (no bridge); room, host creates, guest searches+joins, 1 rollback battle, result, back to the lobby, a rematch |
| `two-pc` | 1 | 2 | the same on two PCs (DEV hosts, the test PC joins) through the bridges |
| `lobby-pc` | 1 | 1 | one game on the test PC from boot to its own Endless lobby, with pictures; no battle |
| `two-bridge` | 2 | 2 | `two-hub`'s first battle through two `--local` bridges |
| `host-quit` | 2 | 3 | the host quits: guests return cleanly (host migration later) |
| `two-rollback` | 3 | 2 | the §4.2 L2 rows, 1 match each |
| `two-rollback-rematch` | 3 | 2 | 5 battles in the 0 ms row: round/frame restarts, 6 starts per session |
| `three-rollback-spect` | 3 | 3 | 2 fighters + 1 GGPO spectator |
| `four-rollback` | 3 | 4 | 2v2 with 4 humans if the game's online mode allows it (open question), else 2 fighters + 2 spectators |
| `drop-mid-battle` | 3 | 3 | kill one fighter's process at battle frame ~600: the others see the disconnect flow, no crash, the lobby continues |
| `m3-2pc-imp` | 3 | 2 | two PCs, impaired at the bridges, one battle per cell |
| `synctest-online` | 3 | 2 | `SFXT_GGPO=8` on the online battle path (milestone 3 "SyncTest lab") |

(Removed with the switch: `three-spectate`, `four-endless`, the native `drop-mid-battle` and `two-loopback`'s
native-lockstep form; `m3-2pc` was the same as `two-pc`.)

### 5.2 Instance setup (`scripts/e2e/E2e.psm1`)

Run folder `out\e2e\<yyyyMMdd-HHmmss>-<scenario>\`:

```
i0\bin\   unzipped package (scripts/package.ps1 zip: launcher, sidecar, xlive.dll, GGPO, bridge) + sfxt.env
i0\data\  SFXT_DATA_DIR: sfxt.log, xlive.log, press.txt, profile\, shots\
i1\…
provenance.json  artifacts.json  results.json  verdict.json
```

Testing the packaged zip catches packaging mistakes. Each `sfxt.env` (read by the launcher,
`Launcher.cxx` l.149):

```
SFXT_DATA_DIR=<run>\i<n>\data      SFXT_INSTANCE=<n>          SFXT_NAME=E2E-<n>
SFXT_PRESS=1                       SFXT_BOT=1                 SFXT_REPORTS=0
SFXT_XLIVE_TRANSPORT=loopback|bridge   SFXT_XLIVE_ROOM=host | join:<ticket>
SFXT_BRIDGE_LOCAL=1                SFXT_BRIDGE_IMPAIR=<cfg>   SFXT_BRIDGE_PORT=<17000+100n>
SFXT_DELAY=<d> (optional)          (no rollback switch: every online battle is on GGPO)
SFXT_E2E_RUN=<run>                 (loopback transport rendezvous: <run>\loopback\*.port files)
```

Start: `Start-Process <bin>\SfxtLauncher.exe --game "<GameDir>"`; the SFTK pid is the child of
the launcher pid (`Get-CimInstance Win32_Process -Filter "ParentProcessId=…"`). Only pids the
harness started are ever killed. Windows are tiled with `MoveWindow` (2x2 at 960x540) once
each has a main window.

Desktop requirement: the game needs a D3D9 device in an interactive session. When the harness
runs in session 0 (CI runner service) it starts each instance through a scheduled task with
`-LogonType Interactive` for the logged-on user, as `lab/sfxt-testpc.sh` does
(`New-ScheduledTaskAction -Execute <bin>\run.cmd`), and exits 77 (skip) when no user is logged
on.

Preflight (fail fast): `SFTK.exe` sha256 = `fc1d9604…`; artifacts hashed (`artifacts.json`,
re-checked at the end as `test-current-network.ps1` does); no stale `press.txt`; each sidecar
logs `sidecar: … Community build` and `multi-instance: built in` within 30 s; each xlive log has
`XLiveInitializeEx`.

### 5.3 Menus: flow files driven by `SFXT_PRESS`

`SFXT_PRESS=1`: the sidecar polls `<data>\press.txt` every 15 frames, presses the hex mask on
pad 0 for 6 frames, deletes the file and logs `match: test press <mask>` (`Match.cxx` l.453).
No focus needed, so it works for 4 background windows and remotely (L3). The deletion is the
acknowledgement: the harness writes the next press only after the file is gone.

`scripts/e2e/flows/<role>-<scenario>.flow`, one step per line, every wait has a timeout and a
screenshot on failure:

```
# host-two.flow (button masks: confirm 0x40 per Match.cxx l.423 (Community); directions
# 1/2/4/8 as SF4 per Sidecar.cxx l.1520; back/cancel: to capture with SFXT_PAD_LOG=1)
wait  sidecar  'sidecar: SFxT Ember'            60s
wait  sidecar  'mode: .*Title'                  90s     # new mode log line, §6
press 0x40                                              # title -> main menu
press 0x2 ; press 0x2 ; press 0x40                      # main menu -> online (cursor path: guess, to record)
wait  sidecar  'mode: .*OnlineBattleMenu'       30s
press 0x40                                              # create session / Endless
wait  xlive    'XSessionCreate'                 30s
wait  xlive    'XSessionModify flags 0x0000002f' 30s
emit  ticket   sidecar 'online: room ticket (\S+)'      # hands the ticket to guests
wait  xlive    'XSessionJoinRemote' x1          120s    # x(N-1) for N members
press 0x40                                              # start (host)
wait  xlive    'XSessionStart'                  120s
shot  lobby-start
```

Character and stage select: confirm on the default cursors (no forced picks: the native flow
owns the select; `SFXT_FORCE_PICKS` stays for the forced Versus only). The exact cursor paths
are recorded once by hand with `SFXT_PAD_LOG=1` and screenshots and then kept in the flow
files; the plan does not guess them further.

### 5.4 Battle: bots

`SFXT_BOT=1` puts the bot on this peer's pad in battle (specials, supers, throws, charge;
seeded per process, `Sidecar.cxx` l.1518). Online, the bot must feed the **local player's**
device only (pad 0), and only in battle, so it never fights the menu driver. +bound a match to about 1-2 minutes.

### 5.5 Impairment

Milestone 2-3 scenarios route all traffic (game sockets, TCP, GGPO) through the members'
bridges, so the impairment shim lives in one place: the bridge (§4.1), configured per member
by `SFXT_BRIDGE_IMPAIR`. `two-loopback` (milestone 1, no bridge) runs unimpaired only.
Asymmetric rows set the impairment on one member's bridge only (both directions via
`to=` rules on the others).

### 5.6 Log contract (new lines the product must emit)

| Source | Line | When |
|---|---|---|
| sidecar | `sidecar: multi-instance: built in \| patched (13d7) \| unknown bytes, not patched` | DllMain |
| sidecar | `mode: <RTTI class>` | each change of the active NetworkMode/menu screen (ClassName() exists; location of the mode manager: open) |
| sidecar | `online: room ticket <ticket>` / `online: joined room <ticket> as member <m>` | room up |
| sidecar | `e2e: battle <b> start: members <n> fighters <slots> spectators <slots> delay <d> netcode ggpo` (always ggpo) | the plan, or the battle's end if it never had one |
| sidecar | `net: online battle <b> cancelled (<why>): ...` | its session cannot open (no seat, invalid plan, a member without rollback, no layout, GGPO refused) or another member cancelled it: a verdict failure |
| sidecar | `e2e: battle <b> over: frames <F> rounds <a>-<b> winner <side>` | MatchOver flow state |
| sidecar | `e2e: battle <b> summary {"rollbacks":…,"deepest":…,"replayed":…,"held":…,"refused":…,"finals":…,"desync":-1,"slowest_ms":…}` | after over |
| xlive | `xlive: <Function> <args>` for every online ordinal, `xlive: <Function> -> <result>` on completion | always, to `<data>\xlive.log` |
| bridge | `JOINED/LEFT/FULL/TICKET` (exist), `STATS sent … dropped … delayed_ms_mean …` | exit |

### 5.7 Verdict (`scripts/e2e/Test-E2eVerdict.ps1`)

A pure function of the instance logs (as `soak_verdict`): parse each `data\sfxt.log`,
`xlive.log`, bridge output; group by battle; apply §4.3 with the cell's L, J, d; write
`verdict.json` (`{passed, checks:[{name, measured, limit, ok}]}`) and print one line per
check. Unit-tested by `SfxtE2eVerdict` (ctest, label `unit`) on `tests/e2e/fixtures/*.log`:
a clean 2-player run, a desync, a missing match-over, a held-frame run in an expect-held cell,
a run with no rollbacks in an impaired cell (must be invalid), mismatching finals across logs.

### 5.8 Screenshots and receipts

`scripts/e2e/GameWindow.psm1` takes over `D:\sfxt-re\tools\game-drive.ps1` into the repo with
a `-Pid` parameter (today's `Window` takes the first SFTK process): `Save-GameShot -Pid -Path`
via `PrintWindow(hwnd, PW_RENDERFULLCONTENT)` so background/occluded windows can be captured
(guess: verify it returns D3D9 content; else fall back to focus + CopyFromScreen as now).
Shots: lobby, each select screen, battle at ~10 s, result, and on any failed wait. Receipts as
`test-current-network.ps1`: `provenance.json` (branch, commit, source fingerprint, scenario,
cell, game sha), `artifacts.json`, `results.json`.

### 5.9 Budget

Boot ≈ 40 s (the sidecar's own AutoRoom waits 2400 frames past boot), menus ≈ 30 s, a short
match ≈ 90 s: about 3 min per 2-instance cell; `two-rollback` full row set ≈ 25 min nightly.

Measured on the test PC (alpha matrix, 2026-11-10): fast boot to the main menu 7-10 s and the Endless lobby
10-20 s later; a room match 3.7-4.9 min, of which the lobby to the battle's start is about 2 min (the game's own
select screens) and the battle 1.5-3.7 min; the copy to the test PC 40-65 s and the end 75-110 s game by game. §11
has what E2E-SPEED changed and the estimate for the next round.

---

## 6. Changes the plan forces (product side, small)

1. **Sidecar**: `SFXT_DATA_DIR`; the multi-instance check (§1.1); `mode:` and `online:` and
   `e2e:` lines (§5.6); bot on the local device in online battles; N-way `sum` exchange;
   `SFXT_DELAY` honoured for online GGPO; `static_assert` on the GGPO input size; extract
   `MultiInstanceState`, desync-sum bookkeeping and delay choice into testable headers.
2. **xlive.dll**: core library + `ITransport`; `loopback` transport for one PC (rendezvous
   through `SFXT_E2E_RUN`); `SFXT_INSTANCE` identity; `SFXT_XLIVE_ROOM` to host/join a given
   room without the room UI; `xlive.log`.
3. **Bridge**: `lib.rs` split; `--local`; `--impair` / `SFXT_BRIDGE_IMPAIR`; per-remote-member
   loopback ports for the GGPO mesh and game sockets; `STATS` line.
4. **Launcher**: nothing (sfxt.env per bin folder covers env); it must keep passing the
   environment through.

## 7. Layer 3: two machines

Dev PC (host + optionally a second instance) and the test PC `fraccie@192.168.0.189`, game
`F:\Street Fighter X Tekken Rollback ALPHA\Street Fighter X Tekken\SFTK.exe` (fc1d9604; not
modified, sha checked in preflight). `scripts/e2e/Invoke-TestPc.ps1`:

1. Package (`scripts/package.ps1`), `wsl -e scp -o BatchMode=yes <zip> fraccie@192.168.0.189:F:/sfxt-e2e/<run>/`.
2. Remote agent: `Get-Content scripts/e2e/testpc-agent.ps1 -Raw` prefixed with its parameters,
   piped `| wsl -e ssh -o BatchMode=yes fraccie@192.168.0.189 "powershell -NoProfile -Command -"`.
   The agent: preflight (sha, no SFTK of ours running), expand the zip to
   `F:\sfxt-e2e\<run>\i<n>\bin`, write `sfxt.env` and `run.cmd`, register and start the
   scheduled task `SfxtE2e<n>` (`New-ScheduledTaskPrincipal -UserId fraccie -LogonType
   Interactive`), print the SFTK pid. Subcommands: `press <n> <mask>` (writes the remote
   press file: no focus needed), `wait <n> <log> <regex> <timeout>` (polls with
   Select-String every 1 s), `shot <n>` (a one-off scheduled task running GameWindow in the
   desktop session), `collect` (zips data dirs), `stop` (kills only the recorded pids,
   unregisters tasks).
3. The host starts locally first; its ticket goes into the guest's `SFXT_XLIVE_ROOM=join:<t>`.
4. Flows as §5.3, with the remote steps executed through the agent; verdict as §5.7 on the
   fetched logs (`wsl -e scp` back to `out\e2e\<run>\remote\`).
5. Routes: LAN direct (Iroh direct path), then `--relay-only` (real relays over the internet),
   then impaired rows on top of LAN (§4.2).

Supersedes `lab/sfxt-testpc.sh` for this work (that script targets `E:\GAMES\…\SFTK.dbg.exe`,
the Steam build). CI: the GitHub runner can run this only where it has the ssh key and WSL;
the default is a nightly scheduled task on the dev PC plus manual runs; `.github/workflows/e2e.yml`
(`workflow_dispatch` + schedule) runs `Invoke-E2e.ps1` on a runner labelled `sfxt-desktop`
(autologon desktop, game installed), and `Invoke-TestPc.ps1` only with input `two-pc: true`.

## 8. Files to create

| Path (sfxt checkout) | Purpose |
|---|---|
| `tests/CMakeLists.txt` | all `Sfxt*` ctest entries (§3.1) |
| `tests/xlive/{fake_transport.hxx, xlive_exports_test.cxx, xlive_session_test.cxx, xlive_address_test.cxx, xlive_sockets_test.cxx, xlive_overlapped_test.cxx, xlive_qos_test.cxx, xlive_notify_test.cxx, xlive_trace_replay_test.cxx}` | §3.4 |
| `tests/xlive/data/{host-sequence.txt, guest-sequence.txt}` | trace replay scripts |
| `tests/ggpo/{impair.hxx, ggpo_mesh_impairment_test.cxx}` | §3.3, §4.1 |
| `tests/data/impair-golden.json` | shared C++/Rust impairment vector |
| `tests/sidecar/{multi_instance_patch_test.cxx, desync_sums_test.cxx, delay_choice_test.cxx, pacing_worst_rift_test.cxx}` | §3.5 |
| `tests/e2e/fixtures/*.log`, `tests/e2e/verdict_test.ps1` | verdict tests |
| `rust/sfxt-bridge/src/{lib.rs, route.rs, impair.rs, frame.rs, local.rs}` | bridge split |
| `rust/sfxt-bridge/tests/{star.rs, game_sockets.rs, ggpo_mesh.rs, impair_e2e.rs}` | §3.2 |
| `scripts/test.ps1` | configure/build/ctest/cargo by label |
| `scripts/test-network.ps1`, `scripts/tests/bridge-star-public.ps1`, `scripts/tests/ggpo-matrix.ps1` | public-network acceptance, full impairment matrix |
| `scripts/e2e/{Invoke-E2e.ps1, E2e.psm1, GameWindow.psm1, Test-E2eVerdict.ps1, matrix.json, Invoke-TestPc.ps1, testpc-agent.ps1}` | L2/L3 harness |
| `scripts/e2e/flows/{host,guest}-{two,three,four}.flow`, `…-rematch.flow`, `…-drop.flow` | menu scripts |
| `.github/workflows/ci.yml` (Test step), `.github/workflows/e2e.yml` | CI |

## 9. HOOKS: the real runs (prepared 2026-11-10, not run yet)

Package HOOKS (BUILD_PLAN §3) was built, unit-tested and dry-run only: the test PC was busy and DEV is the owner's. These
runs settle it, all on the test PC alone (the owner's rule: no game on DEV), each from DEV in a fresh PowerShell in the
checkout of `pkg/HOOKS`. `Invoke-E2e.ps1` takes `D:\sfxt-re\tmp\testpc.lock` itself (wait while another run holds it).

```powershell
# Once: the build and its package (dist\sfxt-ember-<version>.zip, the newest is what Invoke-E2e takes).
scripts\build.ps1; scripts\package.ps1
$s = Get-Date -Format 'yyyyMMdd-HHmm'; $runs = "D:\sfxt-re\tmp\e2e-runs\$s-hooks"
# 1. The menu's own create, traced (lobby-pc: one host, FLOW's walk, SFXT_LOBBY=flow SFXT_TRACE_CREATE=1 in matrix.json).
scripts\e2e\Invoke-E2e.ps1 -Scenario lobby-pc -Cell clean -OutDir "$runs\trace"
# 2. The room scenarios with the direct calls (matrix.json: SFXT_LOBBY=hooks), clean and per-seat impaired.
foreach ($n in 2, 3, 4) { foreach ($cell in 'clean', 'hub-seats') {
    scripts\e2e\Invoke-E2e.ps1 -Scenario "testpc-$n" -Cell $cell -OutDir "$runs\testpc$n-$cell" } }
# 3. Only if a hooks run fails: the same scenario with FLOW's walk, for comparison.
scripts\e2e\Invoke-E2e.ps1 -Scenario testpc-2 -Cell clean -ExtraEnv @{ SFXT_LOBBY = 'flow' } -OutDir "$runs\testpc2-clean-flow"
```

What each run must show in every instance's `data\sfxt.log` (beyond the flows' own waits, `member-roombattle{2,3}.flow`
and `host-lobby.flow`):
- **Trace (1).** `lobby: entry flow (SFXT_LOBBY=flow)`, `lobby: trace: SFXT_TRACE_CREATE`, one `lobby: trace:
  Game_XLive vf2 create (the game's, this <p>): <21 dwords> | ...` and `lobby: trace: Game_XLive vf2 -> 0`. Compare the
  21 dwords with what `lobby::EndlessCriteria` makes from the same save (the hooks' `lobby: hooks: call Game_XLive vf2
  create` line in run 2's seat 0 log, the same seed save): every dword equal settles LOBBY_HOOKS open question 1; a
  difference is a bug in the port (ADDRESSES.md "HOOKS" has the table), not a guess to keep.
- **Host (2, seat 0).** `lobby: entry hooks`, `lobby: hooks: host: Create Endless`, `lobby: hooks: call Game_XLive vf2
  create`, `session state 0 -> 2` (any states between are news), `root launch Invitation`, `lobby: hooks: host: Game
  Launch Invitation takes Invitation Transit EndlessBattle's row`, then `flow: NM_EndlessBattle Launch Init`,
  `OB_EndlessBattle`, `EndlessBattle Launch Init`, `lobby: in the Endless lobby as host` and no `flow: NetworkMenu`,
  `OnlineBattle Launch Init` or `lobby: main menu press`. In xlive.log: `XSessionCreate ... host 1` once.
- **Guests (2).** `lobby: hooks: guest: the room host's lobby is open`, `EmberNet_AcceptRoomInvite -> 1` (a few `-> 0`
  first are fine), `xlive posted the room host's invite`, `the game took the invite (Game Launch Invitation)`,
  `lobby: in the Endless lobby as guest`; in xlive.log `EmberNet: room invite: seat 0's session ...`,
  `XInviteGetAcceptedInfo 0 session ... -> 0`, `XSessionSearchByID results 1`, `XSessionCreate ... host 0`.
- **Ready and battles (2).** `lobby: Ready for the room's match (Session_XLive vf26, ask 1): sent` on each match's
  fighters only, then the flows' `e2e: battle <n> start` lines and the verdict's pass, as with FLOW (ROOM-BATTLE).
- **Every run.** No `lobby: hooks: fallback`, no `lobby: hooks: gave up`, no `lobby: gave up`; a fallback line names
  the step that did not behave as the static RE says (then compare with run 3's FLOW log). No crash report.

Known risks to look at first if a run fails (all static guesses, BUILD_PLAN HOOKS "Not run"): vf2 from the main menu
before NetworkMode ever ran (the host's `session state` lines stop below 2: fallback after 15 s); the Transit row for a
Launch lookup (no `NM_EndlessBattle Launch Init` after the swap: give-up after 30 s); the invite's title id (the guest's
`the game did not launch the invitation in 8.0 s`); the early ready bit and the lobby's queue (a match whose fighters
are Ready but never start: the verdict's `no battle came within 4 minutes`).

## 10. 2V2: the real runs (prepared 2026-11-10, not run yet)

Package 2V2 (BUILD_PLAN §3) was built, unit-tested and dry-run only. On the test PC alone, from DEV in the checkout of
`pkg/2V2`, as §9:

```powershell
scripts\build.ps1; scripts\package.ps1
$s = Get-Date -Format 'yyyyMMdd-HHmm'; $runs = "D:\sfxt-re\tmp\e2e-runs\$s-2v2"
# 1. The room pairs 1v1 and a challenger wins (results known: SFXT_BOT_IDLE per seat).
scripts\e2e\Invoke-E2e.ps1 -Scenario testpc-3-challenger -Cell clean -OutDir "$runs\challenger"
# 2. The 2v2 team battle on four machines, clean and per-seat impaired.
foreach ($cell in 'clean', 'hub-seats') { scripts\e2e\Invoke-E2e.ps1 -Scenario testpc-4-2v2 -Cell $cell -OutDir "$runs\2v2-$cell" }
# 3. The ROOM-BATTLE rooms again (the pairing changes them too), and once without it for comparison.
foreach ($n in 3, 4) { scripts\e2e\Invoke-E2e.ps1 -Scenario "testpc-$n" -Cell clean -OutDir "$runs\testpc$n" }
scripts\e2e\Invoke-E2e.ps1 -Scenario testpc-4 -Cell clean -ExtraEnv @{ SFXT_LOBBY_PAIRING = '0' } -OutDir "$runs\testpc4-nopairing"
```

What each run must show (beyond the flows' waits, `member-roomchallenger.flow`, `member-roombattle2v2.flow`):
- **Every member.** `lobby: pairing: this machine is player <id8> in the lobby's session (told the room)` and one `seat <s>
  is player ...` per other member; `room: match 1 starts (..., <k> machines, <w> watching)` with every member counted.
- **The room's host (seat 0).** Per match `lobby: pairing: the room's match is ... (this machine pairs it)`, then `queue
  fill ... -> the room's ...` or `the lobby's matchup is the room's ...`; a `... to the back of the queue` now and then
  is fine (a match that changed with no lobby event), one every 5 s for a minute is not. No `queue fill ... stands` once
  every member said its id.
- **2v2.** On seats 0 and 1 (the points) `Form Team with seat 2|3 ... the room's partner`, `Form Team (LobbyEvent IListener
  vf10, ...) -> 1` and `team with seat 2|3 ... formed`; on seats 2 and 3 `Yes on the team box (handle 0x.., try 1): the room's
  point (seat 0|1, ...) asks for this team (the box's default: No)`, `Yes on the box (... default button 1): answer +0x54 =
  0, close C 0x9DF830 (state 4)` and `team with seat 0|1 ... formed` (2V2-FIX; a try 2 or 3 says the first was lost; `still
  up after 3 tries` or `the team box's Yes (the box is left to the player) not made` means the direct Yes did not take;
  a `FAILED:` line on any seat is a fail, `Confirm on the team box` on a partner is the old build); `dialog: ID_DLG_NOB_0209` there and `ID_DLG_NOB_0207` on the points, never
  `ID_DLG_NOB_0208` (a refusal); then `the lobby's matchup ... is the room's two teams: Ready` on all four, `e2e:
  director slots 4 types ...` and `e2e: battle 1 start: members 4 machines <the four seats> spectators - ...`, the
  verdict's pass, and `room: match 1 over: side1|side2 (winners 2)`. A `the game paired other teams` failure says the
  four-slot side map (ADDRESSES.md "2V2", a guess for four) is wrong.
- **Challenger.** `room: match 1 over: side1`, `match 2 is the next online battle: fighters 0,2`, `match 2 over: side2`,
  `match 3 is the next online battle: fighters 1,2`.

## 11. E2E-SPEED: two runs at once and shorter cells (prepared 2026-11-10, not run yet)

The alpha matrix (10 runs on the test PC, one after the other, every cell playing the scenario's matches) takes
about 2 h 13 min without retries: measured testpc-2 clean 12.0, testpc-2 hub-seats 9.7, testpc-3 clean 13.1,
testpc-3 hub-seats 12.4 min; estimated testpc-4 clean ~17, testpc-4 hub-seats ~15, testpc-4-2v2 clean ~13 and
hub-seats ~12.5, testpc-3-challenger ~17.5, testpc-2 hub-1way-100 ~10.5 min (2.8 min a run plus 4.6 a match).
Package E2E-SPEED (scripts/e2e, tests/e2e) changes how the runs are made, not what they judge:

- **Matches per cell** (matrix.json `cells.<c>.matches`): the delay and loss cells play 1 match; `clean` plays the
  scenario's own count, which is what covers the room's rotation (testpc-2/3, 2v2: 2; testpc-4, the challenger: 3).
  `plan.json` `battles` is that number, so the verdict's completion check asks for exactly the battles played.
- **Two runs at once.** A run of up to two games takes one instance group of the test PC (`-Group a|b`: slots 0-1 or
  2-3, their copies, ports, hub link, tasks, tiles and lock); `Invoke-E2eMatrix.ps1` packs a list: two-game runs two
  at a time, 3-4 game runs alone (the whole machine: `testpc.lock` and both group locks), back to back.
- **Fail fast.** `guard` steps end a run at a cancelled battle or a room match over as `failed`/`abandoned` (the
  sidecar's 4-minute no-battle limit stays); before, the flow waited out a 4-8 minute timeout first, then failed.
- **Fewer round trips.** The copy is one tar per machine and the end one call plus one scp (fallback: game by game).
  Boot needed no change: every boot wait is already on a log line (`fastboot: main menu after`), and the lock retry
  is 5 s instead of 30 s.

Estimate for the same 10 runs (`Invoke-E2eMatrix.ps1 -DryRun`, 1.5 min a run plus 4.6 a match): 82.5 min packed
(testpc-2 clean in group a beside testpc-2 hub-seats then hub-1way-100 in group b, 12.2 min; then the seven 3-4 game
runs, 70.3 min), 93 min one after the other. Without the one-tar copy and one-call end (2.8 min a run) it would be
about 94 min packed.

```powershell
scripts\build.ps1; scripts\package.ps1
$s = Get-Date -Format 'yyyyMMdd-HHmm'
scripts\e2e\Invoke-E2eMatrix.ps1 -OutDir "D:\sfxt-re\tmp\e2e-runs\$s-alpha2" -Runs testpc-2/clean, testpc-2/hub-seats,
    testpc-3/clean, testpc-3/hub-seats, testpc-4/clean, testpc-4/hub-seats, testpc-4-2v2/clean, testpc-4-2v2/hub-seats,
    testpc-3-challenger/clean, testpc-2/hub-1way-100
```

What to look at first in that round: the two group runs' consoles (`hub on testpc: LINK 16900` and `16910`, windows
tiled on the top and bottom rows), each run's `one-tar copy failed` or `one-call end failed` line (the fallback ran:
the run is still judged, the speed-up is lost), and on the test PC after the matrix no `SfxtE2e*` task, no SFTK and
no `E:\GAMES\sfxt-bin\e2e\<run>` folder.

## Open questions

1. Menu cursor paths from the title to LIVE Battle → create/search, and the back/cancel
   button mask on Community: record once with `SFXT_PAD_LOG=1` and screenshots.
2. Where the active NetworkMode / menu screen object lives (for the `mode:` line); Steam RTTI
   names it, Community has no names applied in IDA yet (fix11.i64 was still analysing).
3. (Closed by ROLLBACK-ONLY: no native-netcode battle, no native checksum. Every battle has the GGPO
   frame key of its `sum` lines.)
4. Whether the native online mode lets 4 humans play 2v2 (not seen in the trace); `four-rollback`
   falls back to 2 fighters + 2 spectators until known.
5. Exact XDK error codes the game checks (session full, unknown XNADDR, QoS pending) and the
   XNADDR flags of XNetGetTitleXnAddr; a guest-side XLLN trace is still missing (TRACE_SPEC Q1).
6. iroh 1.1 calls for a relay-less, discovery-less local endpoint (`--local`); fallback is a
   plain-UDP test link.
7. `PrintWindow(PW_RENDERFULLCONTENT)` on SFxT's D3D9 window: content or black?
8. Does the Community build on the test PC need Steam running (the launcher sets SteamAppId);
   does a CI desktop runner need a Steam session?
9. Can 4 instances hold 60 fps on one PC (GPU/CPU)? If not, 4-member one-PC runs use the
   `slowest frame` warning only and the 4-player rollback bounds are judged on L3.
10. Auto delay is capped at 4 frames, so links over ~200 ms one-way always hold frames; raise
    the cap (Ember allows 10) or accept it: a product decision the matrix will inform.
11. `g_netRefused` semantics: confirm that any refused rollback is a failure.

## 12. E2E-QUICK: one match, one round, 30 s (prepared 2026-11-11, not run yet)

For releasing while players test. Package E2E-QUICK (src/sfxt LobbyHooks/LobbyCalls, scripts/e2e, tests) makes each
match short and plays one per cell, without changing what is judged:

- **One round, 30 s.** `SFXT_TEST_ROUNDS=1`, `SFXT_TEST_TIMER=30` in matrix.json `env` (I11): the host's direct create
  sets the criteria's rounds and timer, which every member's battle reads from its session copy (§5.4).
- **One match per cell.** A cell plays `matches` (default 1); a scenario keeps more where it needs the rotation
  (`matchesByCell`: testpc-3 clean 2, testpc-4 and testpc-3-challenger clean 3; the M1 two-hub/two-pc rematch 2).
- **Rollbacks exercised** is info, not validity, when the measured ping fits the delay (§4.3).
- tar is `C:\Windows\System32\tar.exe` on both machines (Git's tar broke the one-tar copy); a remote tar never sits in
  a path with a space (the drop-in's `SFxT Ember`, whose logs did not come back).

Estimate (`Invoke-E2eMatrix.ps1 -DryRun`: 1.5 min a run plus 3.0 a match, a guess until measured: the lobby's 2 min
plus about 1 min of battle, intros and results): testpc-2 one cell 4.5 min. The quick release set
(`-ExtraEnv @{ SFXT_LINK_DELAY_MS = '30000' }`, about 0.5 min more a run): testpc-2/hub-1way-100 then testpc-4/hub-seats
(the four-game run takes the whole machine, so they go one after the other), about 10 min.

```powershell
$s = Get-Date -Format 'yyyyMMdd-HHmm'
scripts\e2e\Invoke-E2eMatrix.ps1 -OutDir "D:\sfxt-re\tmp\e2e-runs\$s-quick" -Runs testpc-2/hub-1way-100, testpc-4/hub-seats -ExtraEnv @{ SFXT_LINK_DELAY_MS = '30000' }
```

What to look at first: the host's `lobby: test rules (SFXT_TEST_ROUNDS/SFXT_TEST_TIMER): rounds 1 ... timer 30 s` line, and
every `e2e: battle 1 over` with at most one round won (`rounds 1-0`, `0-1` or `0-0`).
