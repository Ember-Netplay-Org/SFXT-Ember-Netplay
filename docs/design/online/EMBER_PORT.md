# SFxT online: the port from SF4 Ember, file by file

Status: spec, 2026-11-08. Scope: what SFxT takes from SF4 Ember for the native online
flow (`../SFXT_ONLINE.md`) with 2, 3 and 4 players, and how. Covers (a) the Ember
submodule move to the newest V2 UI with the red palette, (b) the netplay components and
their CMake targets, (c) the online screens in V2 red, and (d) every two-player
assumption to lift.

All git results below are from a throwaway clone outside the repo,
`D:\sfxt-re\tmp\ember-merge` (`git clone --shared` of the submodule plus its
`origin/*` refs as `up/*`). The submodule checkout in `sfxt\ember` was not touched. The
build check used `D:\sfxt-re\tmp\ember-merge-build` with a patched copy of the SFxT
sources in `D:\sfxt-re\tmp\sfxt-port-full`.

Short Ember hashes are in `FRaccie/SF4-Ember-Netplay`. Game addresses are not needed
for this topic. Where one appears, the build is named.

---

## (a) Latest Ember V2 UI with the SFxT red palette

### A1. Where the submodule is now

| | |
|---|---|
| Pin in `sfxt` (`7375528f`) | `57199b24d` = `origin/sfxt-v2-palette` (`git describe`: v1.1.0-1047) |
| `.gitmodules` branch | `sfxt-host` (= `0d79b34a1`, one commit behind the pin: the pin and the declared branch disagree) |
| Fork point from the V2 line | `9e218c51a` (2026-10-21, "Render test: an Xbox pad's training strip opens with R3") |
| `sfxt-v2-palette` beyond `9e218c51a` | 135 commits. 121 of them are the old `v2-arcade` line, which the newer V2 branches rewrote (patch-different). 14 are unique by patch: the SFxT prototype (12, later moved out by `0d79b34a1`), `55f98032f` (an arcade look, superseded by `513a929e1`), and `57199b24d` SetPalette |

Of the SFxT-only commits, only two still change Ember's tree:

- `0d79b34a1` "Move SFxT to its own repository": removes `src/sfxt/**` (added by the
  earlier SFxT commits, so the net effect is zero) and adds the `SFXT_SOURCE_DIR` hook
  to `CMakeLists.txt`.
- `57199b24d` "v2::SetPalette": `src/ui/V2.cxx` +3/-2 and `src/ui/V2.hxx` +2.

Everything else SFxT needs from Ember is already on the V2 line.

### A2. The newest V2 line (all fork from `9e218c51a`)

Containment, from `git merge-base --is-ancestor`:
`nightly-next ⊂ gluemchen-ui-1101 ⊂ {tabs-dpad, menu-looks, arcade-full-room}`.

| Branch | Tip | Ahead of `9e218c51a` | Not in `arcade-full-room` |
|---|---|---|---|
| `fraccie/nightly-next` | `1decb69b7` 10-29 | 549 | 0 |
| `fraccie/gluemchen-ui-1101` | `148101bec` 11-02 | 598 | 0 |
| `fraccie/menu-looks` | `b51e12961` 11-03 | 720 | 2 (in-game theme folders, SF4-only) |
| `fraccie/tabs-dpad` | `cb1bc90ca` 11-04 | 751 | 5: the v1.5.1 release merges, `8ad369b7e` (Cody knife desync, SF4-only), `cb1bc90ca` (V2 tabs: Up from the top row reaches the tab strip) |
| **`fraccie/arcade-full-room`** | `5b704bddc` 11-05 | **865** (version 1.6.0, release notes 1.5.3) | n/a |

The 11-06/07 branches (`cyberpunk-themes`, `trial-training`, `remote-nightly`, ...) fork
from `nightly-next` and are SF4 feature work. None of them changes the palette API. On
`cyberpunk-themes` and `menu-looks`, `Colors()` still returns the constant
`EmberPalette`.

**Problem: the `arcade-full-room` tip does not compile.** `5b704bddc` removed
`const bool otherOpponent = ...` from `src/ui/ApplicationShell__PostMatch.cxx` but left
two uses (l.295, l.412): `error C2065: 'otherOpponent': undeclared identifier` in
`sf4e_ui`. Its parent `23760a0c7` ("Bridge: cargo fmt ...") builds: `sf4e_ui`,
`sf4e_common`, `sf4e_settings`, `sf4e_localization` and `sf4e_problem_report` all
compiled and linked.

### A3. Why not merge `sfxt-v2-palette`

`git merge-tree --write-tree up/<V2 branch> up/sfxt-v2-palette` conflicts on all five V2
branches. Against `arcade-full-room` that is about 30 or more files (`CMakeLists.txt`,
`cmake/sf4e_brand.cmake`, `docs/**`, all `locales/*.po`, `src/common/RoomLimits.hxx`,
`src/session/RoomModel*`, `src/netplay/SettingsStore.cxx`, ...). The cause is that
`sfxt-v2-palette` carries the old `v2-arcade` line, which the V2 branches rewrote.

Cherry-picking the two live commits conflicts as well:

- `57199b24d` onto any V2 branch conflicts in `V2.cxx` and `V2.hxx`. The V2 line removed
  the BluMint brand (`286b0d186` "Remove the Classic look", and `Brand`/`SetBrand` are
  gone), so `Colors()` is now `return EmberPalette;`.
- `0d79b34a1` conflicts in `CMakeLists.txt`. The V2 line moved the tests into
  `cmake/sf4e_test_targets.cmake` and never had the `Sfxt*` targets.

### A4. Steps (decision: re-apply two commits on the V2 line, do not merge)

These were checked end to end in the throwaway clone: branch `port-test2` =
`arcade-full-room~1` + 2 commits, then `SfxtSidecar.dll`, `SfxtLauncher.exe` and
`SfxtUiLab.exe` built and linked, and the lab rendered.

1. In the Ember fork, create `sfxt-v2` from **`origin/fraccie/arcade-full-room~1` =
   `23760a0c7`**. When the `otherOpponent` fix lands on `arcade-full-room`, rebase onto
   the fixed tip instead.
   - Fallback base: `tabs-dpad` (`cb1bc90ca`), about 120 commits older (no Arcade
     full-room work, no 1.6.0). Both re-applied commits pick onto it cleanly
     (`merge-tree` exit 0).
   - `cb1bc90ca` (tabs Up) is not on `arcade-full-room`. It conflicts there in
     `MenuNavigation.hxx`, `controller_navigation_test.cxx` and `ui_render_training.hxx`.
     Leave it out. It arrives with Ember's next nightly merge.
2. Commit 1, "V2 kit: v2::SetPalette" (the same change as `57199b24d`, written fresh):
   ```cpp
   // V2.cxx, namespace { ... }
   -constexpr Palette EmberPalette{ ... };
   +Palette emberPalette{ ... };
   -const Palette& Colors() { return EmberPalette; }
   +void SetPalette(const Palette& palette) { emberPalette = palette; }
   +const Palette& Colors() { return emberPalette; }
   // V2.hxx, after `const Palette& Colors();`
   +// Ember's brand in a port's own colours (SFxT's red), set once before the first frame.
   +void SetPalette(const Palette& palette);
   ```
   `EmberPalette` is used nowhere else in `src/` (git grep). Keep CRLF: the files are CRLF.
3. Commit 2, "CMake: build SFxT from SFXT_SOURCE_DIR": add the same 5-line block as
   `0d79b34a1`:
   ```cmake
   set(SFXT_SOURCE_DIR "" CACHE PATH "SFXT-Ember-Netplay checkout to build with this tree")
   if(SFXT_SOURCE_DIR)
       add_subdirectory("${SFXT_SOURCE_DIR}" sfxt)
   endif()
   ```
   Put it **before** `include(cmake/sf4e_test_targets.cmake)` and
   `sf4e_check_test_labels()` near the end. SFxT tests registered with
   `sf4e_add_unit_test` are then label-checked like Ember's. (In the test it went at the
   very end and worked for the non-test targets.)
4. Push `sfxt-v2` to the fork. In `sfxt`: set `.gitmodules` `branch = sfxt-v2`, then
   `git -C ember fetch && git -C ember checkout <sfxt-v2 sha>`, then commit the gitlink.
   This fixes the current mismatch between `branch = sfxt-host` and a pin on
   `sfxt-v2-palette`.
5. vcpkg: the overlay GGPO port moves from port-version 17 to 18 (adds
   `event-queue-size.patch`, see B1), so CI rebuilds GGPO once. `ember/vcpkg.json` has
   no other change, and SFxT's own `vcpkg.json` needs none. (The configure found every
   package in `sfxt\out\vcpkg_installed`.)
6. SFxT source changes needed by the new kit. These were all compiled and linked, and
   are the only compile errors:

   | File (SFxT) | Error on the new line | Change |
   |---|---|---|
   | `src/sfxt/ui/RoomScreen.cxx` `ValueRow` (l.77-83) | `PressEntry(..., false, valueWidth)`: C2664. `DrawMenuRow(d, e, b, enabled, valueWidth, 14*s)`: C2660 | `const MenuRowLayout layout = LayOutBoardRow(e, b.min, b.W());` then `PressEntry(nav, rows, e, b, action, false, layout)` and `DrawMenuRow(d, e, layout, e.enabled)` |
   | `RoomScreen.cxx` `UseLook` (l.113) | `v2::SetOn` missing (V2 is the only look since `286b0d186`) | delete `v2::SetOn(true);` |
   | `RoomScreen.cxx` `Draw` (l.134) | `MenuNavigation::selectSteps` missing (removed in `6dd2ec113`) | delete the line. Behaviour change: Select on a word-valued row (Stage, Your delay) no longer steps it. On the V2 board, Select opens a choice popup (`GameMenu::DrawBoardRow` / `bodyChoices`), and RoomScreen draws its own rows. Either move the Rules panel to `GameMenu::DrawBoardRow` with a `BoardRowStyle`, or step on Left/Right only. Verify with `SfxtUiLab` |
   | `src/sfxt/RoomOverlay.cxx` l.56, `src/sfxt/lab/SfxtUiLab.cxx` l.183 | `ApplyTheme(scale, 1.f, true)`: C2660 (the `em` flag was removed in `286b0d186`) | `ApplyTheme(scale, 1.f)` |

   `Sidecar.cxx`, `Room.cxx`, `Match.cxx`, `System.cxx`, `Reports.cxx`, `Expiry.cxx` and
   `Launcher.cxx` compile unchanged. `v2::Hint` gained `labelOnly = false`, and the
   aggregate init `{glyph, label}` still compiles. `SfxtUiLab --size 1280x720 --shot`
   wrote all 8 states. The lobby renders in the red palette on the new kit
   (`D:\sfxt-re\tmp\ember-port-shots\2-lobby.png`).
7. Optional follow-up in RoomScreen: drop the hand-written `Link()` edges (l.24-27). The
   V2 line moves the focus by where `PressEntry` drew each row
   (`MenuNavigation::Place`, `6dd2ec113`).

**The red reaches only `v2::Colors()` users.** The constant
`theme::palette::Ember = IM_COL32(255,135,56,255)` (`Theme.hxx:25`) is still compiled
into `Theme.cxx` (16 uses, among them the ImGui style colours), `MatchHud.cxx` (13, plus
the literal orange "vs" and score at l.179 and l.255), `PublicRoomsCards.cxx` (11),
`NameMarks.cxx` and `ButtonLayoutScreen.cxx`. Decision needed: to reuse `MatchHud` or the
public-room cards in red, add a third Ember commit that reads the accent from
`v2::Colors().accent` in those files. That commit would be small, but it touches
`Theme.cxx` and `MatchHud.cxx`, which conflict often. The alternative is to draw SFxT's
HUD with the V2 primitives (see C).

**Expected conflicts on later Ember updates:** only `V2.cxx` `namespace {}` (the palette
line) and the `CMakeLists.txt` tail. Rebase `sfxt-v2` onto each new Ember nightly
instead of merging.

---

## (b) Netplay components to reuse, and how to link them

### B1. The GGPO fork

`ember/vcpkg-overlays/ports/ggpo` is pinned to `adanducci/ggpo@c88b667`. SFxT already
builds this overlay through `vcpkg-configuration.json` → `./ember/vcpkg-overlays/ports`.

On the V2 line `portfile.cmake` applies **17 patches** (the plan's "14" is out of date).
`install-cmake-export.patch` is build-only. The 16 behaviour patches are:

| Patch | Effect, and whether it matters for 2-4 peers |
|---|---|
| `reject-invalid-udp-messages`, `bound-input-decoding` | Drop malformed or oversized UDP messages. Matters more for us, because the bridge delivers datagrams from several members on one socket |
| `confirmed-frame-accessor` | `ggpo_get_last_confirmed_frame`. Use it for desync sums on confirmed frames only (`ConfirmedCheckpoint.hxx`) |
| `spectator-poll-capacity`, `spectator-handle-control`, `spectator-catch-up` | Spectator streams beyond the poll's old sink capacity, the host can drop a spectator handle, and `ggpo_get_spectator_backlog` |
| `pending-output-disconnect`, `disconnect-before-input`, `input-gap-disconnect` | A peer that sends nothing, or leaves a gap, ends cleanly instead of asserting |
| `stalled-input-repair` (+ `input-repair.h`, `input-bits.h`) | Repairs inputs after a stall. Uses `_queue < UDP_MSG_MAX_PLAYERS`, so it is N-player safe |
| `fast-quality-report`, `init-round-trip-time` | Ping is known within a second |
| `sync-retry-timer` | The sync handshake retries on a timer (bridge start-up) |
| `cache-log-config`, `assert-handler` | `ggpo_set_assert_handler` (SFxT uses it, `Sidecar.cxx` OpenSession) |
| `event-queue-size` (new, port-version 18, from `fraccie/ggpo-event-queue`) | `EVENT_QUEUE_SIZE = PENDING_OUTPUT_SIZE + 8`. More remotes give more events per poll, so this one matters for 4 peers |

Limits (installed `ggponet.h`): `GGPO_MAX_PLAYERS 4`, `GGPO_MAX_SPECTATORS 32`,
`GGPO_MAX_PREDICTION_FRAMES 8`. Four human fighters fit exactly. Spectators go through
`GGPO_PLAYERTYPE_SPECTATOR`, added by one fighter: SF4 Ember's rule is "Only P1 adds
spectators" (`sf4e__Game__Battle__System__Ggpo.cxx:39`). A spectator opens
`ggpo_start_spectating(num_players, input_size, port, hostIp, hostPort)`.

**GGPO addresses peers by sockaddr.** With N players, each remote fighter needs its own
loopback endpoint on the bridge. A single `127.0.0.1:7000` with `!pair` (the current
bridge) cannot serve 3 remotes. See D2.

Guess: upstream GGPO's P2P backend has had little testing with more than 2 players (each
endpoint keeps per-queue `peer_connect_status`, and a disconnect of one remote calls
`DisconnectPlayerQueue` for that queue only). Treat 4-peer GGPO as unproven until the
4-peer impairment test (B4) passes.

### B2. Components (V2 line paths, all under `ember/src`)

R = reuse as is, A = adapt, X = leave out.

| Component | Files | Kind / dependencies | Use in SFxT |
|---|---|---|---|
| Pacing | `common/sf4e__PacingController.hxx` | header-only, no dependencies | **R** (in use). With several peers, call `OnRiftSample` with the pair that has the largest positive rift, i.e. the peer we are furthest ahead of, so we pace on the worst peer. The source is `ggpo_get_network_stats(handle).timesync.{local,remote}_frames_behind` over every remote fighter handle. Applied with `AppliedShiftMs` as now |
| Input delay | `common/InputDelay.hxx` | header-only (V2 line: `AutoDelayStyle` Responsive/Balanced/Smooth, `InputDelayFramesFor(rtt)`, bands 80 ms + 70 ms per frame, Auto 1..3, max 5) | **R**. Replaces SFxT's own formula `clamp(1 + (median+16)/34, 2, 4)` (`Sidecar.cxx:2224`). Decision: keep SFxT's 2..4 floor or take Ember's 1..3. Input for N peers: the largest median RTT to any other fighter |
| Auto delay check | `netplay/AutoDelayCheck.hxx` (+ `common/GamePing.hxx`) | header-only, built around "the seated opponent" | **A**: key it by the set of match fighters instead of one `opponent` string |
| Delay preference | `netplay/InputDelayPreference.hxx` | needs `PlayerPreferences.hxx`, nlohmann | A (SFxT's own settings document, see below) |
| GGPO gate | `common/sf4e__GgpoGate.{hxx,cxx}` | in `sf4e_common`; pure, unit-tested (`GgpoGate` test) | **R**. Replaces SFxT's loose flags `g_netStalled`, `g_netStepping`, `g_peerLost` and `g_syncWaitSince` with explicit reasons (lifecycle, pause, warning, prediction stall, terminal) |
| Timeline | `common/GgpoTimeline.hxx`, `common/ConfirmedCheckpoint.hxx` | header-only | **R**. One frame identity for save, load, advance and desync trace. Its signed-16-bit-wrap note applies to SFxT's per-round frame restart (open question in the plan) |
| Disconnect tolerance | `common/GgpoDisconnectTolerance.hxx` | header-only, needs `ggponet.h`; `TimeoutMs 8000`, `NotifyMs 1500` | **R**: call `Apply(session)` in place of `ggpo_set_disconnect_timeout(g_ggpo, 10000)` (`Sidecar.cxx:2228`). SFxT has no notify start today. Check 8 s against loading screens: SFxT chose 10 s because "loading screens may not Present" |
| Abort latch | `common/sf4e__GgpoAbortLatch.hxx` | header-only | **R**. SFxT closes sessions from `DrawOverlay`. The latch guarantees no close while a callback is on the stack |
| State hash | `common/sf4e__StateHash.hxx` | header-only FNV-1a/64, canonical field encoding | **A**. SFxT keeps its live `sum` exchange and `desync-diff.ps1`, and can hash with this class instead of raw sums |
| Rollback audit | `common/RollbackAudit.hxx` | header-only (ranges, node walk) | **R** for the SFxT lab (save→load diff of engine objects) |
| Rollback diagnostics | `common/sf4e__RollbackDiagnostics.{hxx,cxx}` | in `sf4e_common` | R (counters and HUD figures). Replaces SFxT's `RollbackPeak` |
| Spectator policy | `common/SpectatorPolicy.hxx` | header-only; drops slow or unsynced spectator handles (`SlowQueueFrames 32`, `DropQueueFrames 48`) | **R** on the fighter that streams |
| Spectator catch-up | `common/SpectatorCatchUp.hxx` | header-only (`ReserveFrames 4`, `MaxExtraFrames 3`) | **R** in the spectator's frame step. The game's own `OnlineSpectateState` path must allow several engine updates per Present (open question) |
| Watch play | `netplay/WatchPlay.cxx` | `sf4e_watch_play` → `sf4e_tournament_play` → `sf4e_room_model` | X (built on Ember's tournament room model) |
| Latency route / member latency / latency board | `common/LatencyRoute.hxx`, `session/MemberLatency.hxx`, `netplay/LatencyBoard.hxx` | need `EndpointIdentity`, `NetworkRoute`, `RoomModel`, `SessionController` | X as code. Take the band thresholds for the member list only through `ui/LatencyMark.hxx` (see C) |
| Room rules / limits | `common/RoomRules.hxx`, `common/RoomLimits.hxx` | header-only | X. The native NetSys room owns the rules (6 slots, `XSessionModify` 5+1). `RoomLimits::FighterCount = 2` is SF4's |
| Localization | `common/Localization.{hxx,cxx}` + `locales/*.po` | `sf4e_localization` (fmt, advapi32; catalogs generated at configure time from `locales/locales.json`) | **R** for Ember's own strings, already linked through `sf4e_ui`. There is **no runtime catalog API**: SFxT strings either go into Ember's `.po` files (an Ember change) or need an `SF4E_EXTRA_LOCALES`-style hook in `cmake/sf4e_locales.cmake` (decision; until then English literals) |
| Settings | `netplay/JsonFileStore.{hxx,cxx}`, `platform/DurableFile.{hxx,cxx}`; `netplay/SettingsStore` | `sf4e_settings` (nlohmann, `sf4e_localization`, `sf4e_durable_file`) | **R** `json_file::ReadBytes/Parse/Publish` + DurableFile for an `sfxt-settings.json` (delay, HUD, name, last room, public listing). `SettingsStore` itself fixes Ember's launcher/overlay file names: X |
| Problem report | `platform/ProblemReport.{hxx,cxx}` | `sf4e_problem_report` (nlohmann) | **A**: `RedactLine` and `Utf8Tail` for the log tail SFxT already sends to Bugsink (`Reports.cxx`, sentry-native). The Ember multipart/submission flow: X |
| Impairment test | `tests/ggpo_delay_rollback_test.cxx` (`GgpoDelayRollback*` tests, 2 sides through `proxy.peers[side]`), `tests/degraded-connection/` | ggpo, ws2_32, winmm | **A**: copy into `sfxt/src/tests/` and generalise to N peers (2, 3, 4) with per-link delay, jitter and loss |

### B3. CMake (in `sfxt/CMakeLists.txt`; Ember targets as defined on the V2 line)

Already linked: `imgui::imgui sf4e_ui ggpo::GGPO nlohmann_json sentry`. `sf4e_ui` brings
in, through `PUBLIC`, `sf4e_selection sf4e_room_model sf4e_localization sf4e_settings
sf4e_problem_report`. So `Localization`, `JsonFileStore`, `SettingsStore` and
`ProblemReport` are already linkable from `SfxtSidecar`.

Add:

```cmake
# Ember's netplay parts: GGPO gate and rollback diagnostics (the rest are header-only, under src/common).
target_link_libraries(SfxtSidecar PRIVATE sf4e_common sf4e_durable_file)
target_include_directories(SfxtSidecar PRIVATE "${CMAKE_SOURCE_DIR}/src/common")   # <sf4e__GgpoGate.hxx> as Ember includes it
if(BUILD_TESTING)
    sf4e_add_unit_test(NAME SfxtGgpoMesh SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/tests/ggpo_mesh_test.cxx"
        LIBS ggpo::GGPO ws2_32 winmm STD 17 TIMEOUT 60 LOCKS loopback_udp_ports LABELS ggpo)
    # pure: pacing over N rifts, delay choice, room/member model 2-4, desync sum exchange
    sf4e_add_unit_test(NAME SfxtNetModel SOURCES ... STD 17 TIMEOUT 15 LABELS unit)
endif()
```

- `sf4e_common` = `NetworkLink.cxx`, `sf4e__NetUtil.cxx`, `sf4e__GgpoGate.cxx`,
  `sf4e__RollbackDiagnostics.cxx`, `install_paths.cxx`, and it links `iphlpapi ws2_32
  winhttp`. It has no Dimps or game dependency.
- Header-only parts need only the include path `ember/src`, which SFxT already sets
  (`target_include_directories(SfxtSidecar PRIVATE "${CMAKE_SOURCE_DIR}/src")`). Include
  them as `<common/InputDelay.hxx>`.
- Do **not** link `sf4e`, `Dimps`, `Session`, `sf4e_iroh_room` or `sf4e_watch_play`: they
  are SF4 game code or Ember's room protocol.
- `sf4e_add_unit_test` and the labels come from `cmake/sf4e_tests.cmake`, which Ember
  includes before `add_subdirectory(sfxt)`. Allowed labels: `unit ui room ggpo replay
  training discord helper rust sdk publisher script network`. Locks:
  `loopback_udp_ports` for anything that binds UDP.

### B4. GGPO session for 2-4 fighters (replaces `OpenSession`, `Sidecar.cxx:2176-2233`)

```
num_players  = fighters in this battle (2, or 4 for 2v2 with four humans)
input_size   = sizeof(DWORD)            // one pad word per player, as now
for slot in 0..num_players-1:
    player_num = slot + 1               // = the game's pad slot (kPadSlots = 4, Sfxt.hxx:192)
    type = slot == mySlot ? LOCAL : REMOTE(127.0.0.1, bridgePortFor(memberOf(slot)))
if I am the streaming fighter (lowest slot):  add SPECTATOR per watcher (127.0.0.1, bridgePortFor(watcher))
ggpo_set_frame_delay(localHandle, delay)   // own delay only, as Ember
GgpoDisconnectTolerance::Apply(session)
synchronize_input(pads, num_players * sizeof(DWORD)) → g_ggpoPads[0..num_players-1]
```

- The slot comes from the native session's own player order (`Partner_XLive` / the
  StartLoad Battle::Setting), not from host or join. Guess: the native lobby assigns
  slots in join order. Decision: GGPO `player_num` = the game's battle slot, so
  `synchronize_input`'s output can be copied straight into the director's per-player
  rings.
- Spectators of the native session (TRACE_SPEC §4: the host watched a remote-vs-remote
  battle with full-mesh traffic) become GGPO spectators of the streaming fighter. The
  game's `OnlineSpectateState` still runs. Only its input source changes.

---

## (c) Online screens in V2 red

The native lobby, briefing room, selects, versus and result stay the game's own. Ember
screens sit beside the native flow: room creation and joining before it, the member strip
inside it, and the HUD in battle. One `RoomScreen`-style class per screen keeps "plain
data in, actions out" (`RoomScreen.hxx` header comment), with screens for `SfxtUiLab`.

| Screen | Content | Ember parts to build it from | Notes |
|---|---|---|---|
| **Online home** (F10, or before LIVE Battle) | Create room, Join by code, Public rooms, Settings | `v2::Header`, `v2::Panel`, `v2::Button`, `v2::HintBar`; `MenuNavigation` | Replaces today's lobby-first RoomScreen. Its "Host a room" maps to `XSessionCreate` in our xlive |
| **Create room** | name, public/private, slots (2-6, native max 6 = 5+1, TRACE_SPEC §2.3), mode (Endless 1v1 winner stays / 2v2), delay policy | `GameMenu::DrawBoardRow` + `BoardRowStyle` (board rows, choice popup), `v2::RowGround` | Write the result into the `XSessionModify` slots and contexts our xlive answers |
| **Join by code** | paste or type a 12-symbol short code (`short.rs`) or ticket | `ImGui::InputText` on `v2::Box`, `v2::Button` | as `PasteTicket` today |
| **Public rooms** | list: name, members n/6, version, ping band; Join; Refresh | `v2::CardGround` / `v2::RowGround`, `v2::Tag`, `v2::Chip`; from `ui/PublicRoomsCards.hxx` only the free helpers `DrawCardLine`, `DrawCardParagraph`, `DrawChip` | `PublicRoomsPanel` is X: built on `ShellView` (10 uses) and `netplay::publicrooms`. SFxT keeps `sfxt-rooms`. `PublicRoomsCards.cxx` hard-codes the orange (`EmberFaint`) |
| **Member list with ping** (side panel over the native lobby/briefing) | each member: name, slot/side, ready, ping band, route (Direct/Relay), host mark | `ui/RoomCards.hxx` `DrawMemberRow(MemberCardView)` (free function, no ShellView) + `ui/LatencyMark.hxx` (band colour and tip; needs `session/MemberLatency.hxx`, which is header-only over RoomModel and already in `sf4e_ui`'s link set) | Ping per member comes from the bridge (QUIC RTT) and the game's own `:1002` probe |
| **Delay setting** | Auto (Responsive/Balanced/Smooth) or 0..5 frames, with the measured ping and the recommended delay | board row with `InputDelay.hxx` constants | in the room panel and in Settings |
| **In-battle HUD** | ping, rollback frames, delay, connection warning with countdown, spectators n | `ui/Theme.hxx` `DrawMatchStrip(MatchStripView)` (`MatchHud.cxx`, no ShellView) **or** an SFxT strip on `v2::` | `MatchStripView` is 2-sided (`names[2]`, `links[2]`, `badges[2]`). For 2v2 use team names ("A & B"). Its orange is fixed (`palette::Ember`, literals l.179, l.255): needs the Ember accent commit (A4) to be red |
| **Spectate** | room members' matches; Watch; behind-frames; leave | `MatchStripView.spectator`, `behindFrames`; `WatchedPicture` X (SF4 picture-in-picture) | the native session already lists spectators. Our screen only picks |
| **Toasts** (joined/left, host migrated, desync, update) | short notices with a tone | X as code: `ApplicationShell::DrawToasts` is a member of the SF4 shell (`ApplicationShell.hxx:879`) | build a 60-line `ToastQueue` on `v2::CardGround` + `v2::Text` + `ToneMark`-style dot, or extract Ember's into `v2` (Ember change) |
| **Problem report** | comment + send log | `ui/ProblemReportPanel` needs `platform::ServiceSnapshot` (`sf4e_app_services`): X | keep SFxT's Bugsink path. Optionally a v2 dialog |
| **Settings** | name, delay, HUD position, language | board rows | stored with `json_file` (B2) |

The lab must cover every screen (`SfxtUiLab --shot`, plus `--check/--walk` as Ember's
`UiLab` has them on the V2 line), with fake 2-, 3- and 4-member views.

---

## (d) Two-player assumptions to lift

### SFxT sidecar (`sfxt/src/sfxt`, current `online/native` = `7375528f`)

| Where | Assumption | Lift to |
|---|---|---|
| `Sidecar.cxx:2150-2153` | "Host is P1, join is P2" | battle slot from the native session (B4) |
| `Sidecar.cxx:2198` | `ggpo_start_session(..., 2, sizeof(DWORD), port)` | `num_players` = fighters |
| `Sidecar.cxx:2203-2214` | `GGPOPlayer players[2]`, one `g_netRemoteHandle` (`:749`), one remote `g_remoteIp:g_remotePort` (`:751-753`) | arrays of up to 4 handles and endpoints (per member bridge port) |
| `Sidecar.cxx:1593-1599`, `:1425`, `:1500` | `DWORD pads[2]`, `g_ggpoPads = {pads[0], pads[1], 0, 0}` | `pads[num_players]` into all 4 `kPadSlots` |
| `Sidecar.cxx:1475`, `:742` | SyncTest with 2 players, `g_ggpoHandles[2]` | N (the lab can test 4) |
| `Sidecar.cxx:278-282` `LivePad` | the local human is pad slot 0 | the local player's own slot (as the game reads it on the online path) |
| `Sidecar.cxx:755-756`, `:2221-2225` | `g_lastPing`, `g_pings[16]` for "this room's peer"; Auto from one median | per-peer ping; Auto from the worst fighter RTT |
| `Sidecar.cxx:765` `g_pacer`, `:2383` | one rift (one peer) | max rift over remote fighters (B2) |
| `Sidecar.cxx:770-775` `g_peerLost`, `g_syncWaitSince` | one opponent lost ends the battle | per-handle disconnect. Policy for 2v2 when one of 4 leaves (open question) |
| `Sidecar.cxx:148-157` `TeamTotals[2]`, `g_teamStart[2]` | two teams | stays 2 (sides), correct for 2v2 as well |
| `Sidecar.cxx:520-547` HUD cache `[0]`/`[2]` sides | two HUD sides | stays per side. Check 2v2 HUD slots |
| `Room.cxx:56-73` `players[2]`, `paired[2]`, `finished[2]`, `Opponent()` | a match = two members | retired with the forced room (milestone 5). The native NetSys room owns matches |
| `Room.cxx:316-335` `ForOpponent` (`sum`, `setting`) | desync sums go to one opponent | sums broadcast to all fighters and spectators through the host. The host compares all of them |
| `Room.cxx:15-18` line protocol `start <match> <p1> <p2>` | two players per start | gone with the forced room |
| `ui/RoomScreen.hxx:23-24` `Seat::locked` "P3 and P4 stay locked until 2v2"; the lab shows "Locked / Opens with 2v2" | P3/P4 shown but locked | member list of up to 6 (native slots), sides from the session |
| `ui/RoomScreen.hxx:34` `ListedRoom::capacity = 2` | default capacity 2 | from `sfxt-rooms` (6) |
| `Match.cxx` (Battle::Setting forcing, `kPlayers 0x84`) | forced 1v1 Versus | retired (milestone 5) |

### Bridge (`sfxt/rust/sfxt-bridge`)

| Where | Assumption | Lift to |
|---|---|---|
| `main.rs:16, 25` `!pair <a> <b>` | GGPO only between one pair; one loopback port 7000 | `!match <a> <b> [<c> <d>] watch <ids...>`. One loopback UDP port per remote member on each machine (e.g. `7000 + id`). Datagrams are tagged by (from, to) member and relayed through the host for guest↔guest (star), a direct path later |
| `main.rs:45` `MAX_GUESTS = 3`; `rooms.rs:32` capacity `MAX_GUESTS + 1` | 4 members | native allows 6 (5+1): `MAX_GUESTS = 5` when spectators count as members (decision) |
| game-socket channel | does not exist yet | per member pair, per game port (1000 VDP, 1002 VDP ping, 1000 TCP, 1001 UDP), from `../SFXT_ONLINE.md` |

### Ember (only matters where SFxT reuses it)

| Where | Assumption | Effect on SFxT |
|---|---|---|
| `common/RoomLimits.hxx` `FighterCount = 2`, `MaxSpectators = MaxMembers - FighterCount` | SF4 tables are 1v1 | not used (X) |
| `ui/Theme.hxx` `MatchStripView::names[2]`, `links[2]`, `badges[2]`; `SetScoreText(score[2])` | 2 sides | fine for 2v2 as sides. Link state per side means the worst of that team's members |
| `common/sf4e__PacingController.hxx` `OnRiftSample(local, remote)` | one peer | the caller reduces N rifts to one (B2) |
| `netplay/AutoDelayCheck.hxx` `PlayedGame::opponent`, "the seated opponent" | one opponent | key by fighter set |
| `common/GgpoDisconnectTolerance.hxx` | "the opponent's fighter link" | values are fine per link |
| `common/SpectatorPolicy.hxx` | "only P1 adds spectators" | any one fighter: use the lowest slot |
| `tests/ggpo_delay_rollback_test.cxx` | `proxy.peers[side]`, 2 sides | generalise to N |
| `Replay*` / `ReplayInputs[2]` | 2 inputs | not ported now |
| GGPO itself | `GGPO_MAX_PLAYERS 4` | fits 2v2. Not more than 4 fighters |

---

## Open questions

1. Is the `otherOpponent` break on `arcade-full-room` (`5b704bddc`) fixed upstream yet?
   Base on `23760a0c7` until then. Does anyone want `cb1bc90ca` (tabs Up) before Ember's
   next merge brings it?
2. Palette reach: add an Ember commit routing `palette::Ember` uses (`Theme.cxx`,
   `MatchHud.cxx`, `PublicRoomsCards.cxx`, `NameMarks.cxx`) through
   `v2::Colors().accent`, or draw SFxT's HUD and cards on the `v2::` primitives only?
3. The brand mark: the header shows Ember's mark (`v2::BrandMark`,
   `cmake/sf4e_brand.cmake` atlas). Should SFxT supply its own atlas?
4. SFxT strings and Localization: add them to Ember's `locales/*.po`, add an
   extra-catalog hook to `sf4e_locales.cmake`, or ship English only first?
5. Rules row after `selectSteps` went away: move it to `GameMenu::DrawBoardRow` (choice
   popup), or keep stepping with Left/Right only?
   Interim answer (until UI2): Left/Right only, and only for the rows the game honours. Stage and
   Your delay step; Rounds and Timer are information rows (focusable, no Select, no step), because the room
   does not send rules and the match plays the game's own. `Action::Kind::SetRules` stays until UI2
   settles whether rules travel over the room protocol; the lab no longer applies it.
6. Three players: in SFxT's native online, is the third member always a queued or
   spectating member (Endless, winner stays), or can 3 humans play 2v2 with a CPU or with
   one human on two pads? (Guess: queue/spectate only.) This decides whether
   `num_players = 3` ever occurs.
7. 2v2 mapping: how the native session assigns 4 humans to sides and pad slots (also open
   in the plan). This fixes GGPO `player_num`.
8. 2v2 disconnect policy: when one of 4 fighters drops, does the match abort, or does the
   game keep that slot on idle input (GGPO keeps the others running)?
9. Disconnect timeout: Ember's 8 s (`GgpoDisconnectTolerance`) or SFxT's 10 s
   (loading screens without Present)?
10. Auto delay range: Ember's 1..3 (`AutoInputDelayMinimum/Maximum`) or SFxT's 2..4,
    which was chosen to avoid teleporty rollbacks at 150-180 ms?
11. Is 4-peer GGPO through a star relay (guest↔guest doubled RTT) acceptable, or do the
    bridge's direct paths need to come first for 2v2?
12. Should spectators count against the native 6 slots (then `MAX_GUESTS = 5`), or ride
    outside the XSession as bridge-only watchers?
