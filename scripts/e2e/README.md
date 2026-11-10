# E2e harness (one PC)

The harness starts N real game instances on this PC, drives their menus and judges each run from the logs. It
implements TEST_PLAN §5.2-§5.8 and BUILD_PLAN package E2H, adapted to D7 (the hub) and I11 (the environment). A
run needs the game install and a logged-on desktop. The harness's own tests need neither:
`scripts\test.ps1 -Label script` runs `SfxtE2eVerdict` and `SfxtE2eHarness`.

```
scripts\e2e\Invoke-E2e.ps1 -Scenario two-hub                       # newest dist\sfxt-ember-*.zip
scripts\e2e\Invoke-E2e.ps1 -Scenario two-rollback -Cell 100-10-3 -Package dist\sfxt-ember-1.0.0.zip
scripts\e2e\Invoke-E2e.ps1 -Scenario two-hub -DryRun               # folders and sfxt.env only, nothing starts
scripts\e2e\Test-E2eVerdict.ps1 -Run out\e2e\<run>                 # judge a run folder again
scripts\e2e\Invoke-E2e.ps1 -Scenario testpc-2 -Cell hub-seats -Group b   # two games in the test PC's instance group b
scripts\e2e\Invoke-E2eMatrix.ps1 -Runs testpc-2/clean, testpc-2/hub-seats, testpc-4/clean -DryRun   # the packed plan
```

Exit codes: 0 pass, 1 fail, 2 invalid (the run did not exercise what its cell measures), 77 skipped (no
interactive desktop).

| File | What it holds |
|---|---|
| `Invoke-E2e.ps1` | The run: plan, preflight, run folder, hub, launch, flows, receipts, verdict. |
| `E2e.psm1` | The plan from `matrix.json`, `sfxt.env` per instance, the run folder, the live IO, starting and stopping processes, and the receipts. |
| `Flow.psm1` | The flow language (`flows/README.md`) and its interpreter, behind an IO interface. |
| `Verdict.psm1`, `Test-E2eVerdict.ps1` | The TEST_PLAN §4.3 verdict, a pure function of the I10 logs. |
| `GameWindow.psm1` | The game windows by pid: find, tile 2x2, take pictures (PrintWindow, else DXGI desktop duplication, else the screen), type keys. |
| `ShotAgent.ps1` | The test PC's pictures: one agent per remote instance in the console session takes each `shot` the moment it is asked (TestPc.psm1). |
| `matrix.json` | The scenarios (§5.1 with D7; all on GGPO), the cells (§4.2) and how many matches each plays, the common env, the preflight steps and guards, the test PC and its instance groups. |
| `Invoke-E2eMatrix.ps1`, `MatrixRun.psm1` | A list of runs back to back on the test PC: two two-game runs at once (one per instance group), 3-4 game runs alone, a retry per failed run, a summary table. The packing is a pure function (`Select-E2eMatrixNext`). |

## A run

- Folder: `out\e2e\<stamp>-<scenario>[-<cell>]\` holds `plan.json`, `provenance.json`, `artifacts.json`,
  `results.json`, `verdict.json` and `hub.log`. Instance n has its own folders:
  - `i<n>\bin`: the package, unzipped, plus `sfxt.env`;
  - `i<n>\data` (`SFXT_DATA_DIR`): the logs, `press.txt` and `shots\`;
  - `i<n>\dumps`: the crash dumps found for it.
- Ports: instance n uses `B = 17000 + 100n`. Hub scenarios run `sfxt-bridge hub --link 16900`, and each instance
  sets `SFXT_LINK_PORT=16900` and `SFXT_SEAT=n`. Bridge scenarios set `SFXT_ROOM=host`, or `join:${ticket}` for a
  guest, which starts once the host's flow has emitted the ticket.
- Preflight checks:
  - the `SFTK.exe` sha256 matches `matrix.json`;
  - no SFTK is already running;
  - the room's ports are free;
  - no stale `press.txt` is left over;
  - the package has the files the scenario needs.
  
  Each instance's flow then first checks for `Community build`, `multi-instance: built in` and
  `XLiveInitializeEx`.
- Processes: only the pids the harness started are stopped, and each is matched by pid and start time. The hub
  is stopped by closing its stdin, so it prints `STATS`. Before the games are stopped, each running game's bridge
  is asked to leave with Ctrl+C (`Stop-E2eBridge.ps1`, on the test PC through a scheduled task in its desktop
  session), so it prints `STATS` while its sidecar still tees it to `bridge.log`; the report is
  `<data>\bridge-stop.log`. A game killed with its bridge up takes the bridge down at once (the sidecar's
  kill-on-close job): no `STATS`. A dropped instance's bridge is not asked (the drop stands for a crash).
- Session 0 (a CI runner service): instances start through a scheduled task in the logged-on user's session.

## Deviations from the plan, and open points

- **Files.** The harness has two extra modules, `Flow.psm1` and `Verdict.psm1`. They are the seams that let tests
  run without a game, and they keep each file well under the size limit. There is also an extra test
  (`tests/e2e/harness_test.ps1`, ctest `SfxtE2eHarness`) and the expected dry-run listing in `tests/e2e/expected/`.
  Everything stays inside E2H's folders (§5).
- **Flow steps.** Four steps were added to wait/press/emit/shot:
  - `expect`, an order-free wait. The DllMain lines' order is not fixed.
  - `kill`, for the drop and host-quit scenarios. Without it, M2 would have to change the harness.
  - `guard` (E2E-SPEED), a line that fails the run the moment it comes: a cancelled battle, a room match over as
    `failed` or `abandoned`. The verdict of such a run was a fail before too; the run now ends minutes sooner.
  - `stop-after <n>` (E2E-SPEED): a cell with `matches` fewer than the scenario's battles ends its flows there, and
    `plan.json`'s `battles` (what the verdict's completion check counts) is that number.
- **Instance groups (E2E-SPEED).** `-Group a|b` runs up to two games on the test PC's slots 0-1 or 2-3: its own game
  copies, package folders, port bases (`17000 + 100 * slot`), hub link (16900, 16910), task names, tiles, lock
  (`testpc-a.lock`, `testpc-b.lock`) and ssh master, so two such runs share the machine. A run without it takes the
  whole machine (`testpc.lock`, marked, then both group locks) and is laid out as before groups.
- **One tar, one call (E2E-SPEED).** A run's remote copy (packages, tools, save seed, windowed config) is one tar per
  machine, and its end one call (games closed, shot agents and hub stopped, tasks removed, dumps named, the run folder
  packed) plus one scp back; game by game took eight calls per game for the copy and six or more for the end. Each
  falls back to the per-game way when it fails.
- **Label.** TEST_PLAN §5.7 says `unit`; D16 says `script`. The tests use `script`.
- **Reports stay on.** TEST_PLAN §5.2 set `SFXT_REPORTS=0`. The owner wants every dump, so e2e instances report
  like a player's build, and the verdict also fails on any `*.dmp` left in the data folder or in
  `%LOCALAPPDATA%\CrashDumps` for our pids. `artifacts.json` records the symbols zip beside the package, so a
  run's dumps can be matched to their PDBs (package CR).
- **Bridge STATS in bridge scenarios.** The bridge prints the I5 `STATS` line as it leaves (BR2), and the sidecar
  tees its stdout to `<data>\bridge.log` when `SFXT_BRIDGE_LOG` is not 0 (SC2), which every e2e instance's
  `sfxt.env` sets. The harness makes it leave before it stops the game (above): the M3 runs of 2026-11-09 killed
  the games with their bridges up and had no `STATS` line in any `bridge.log`. An impaired bridge cell with a
  missing line fails `bridge stats` (a gate, exit 1) on purpose: STATS is the proof that the shim ran (TEST_PLAN
  §4.3, Bridge). Hub scenarios capture `hub.log` themselves.
- **Finals (VERDICT, 2026-11-09).** The M3 sidecar logs a final sum as `net: final sum <key> <frame> <checksum>`
  (I8's line; the older `net: final frame <F> checksum <C>` still parses), and takes it on every 10th frame of the
  Fight scene only (Sidecar.cxx `InFight`): about 70 % of a battle's frames. Finals coverage is the share of the
  Fight scene's 10th frames, which the verdict reads from the sidecar's `scene: frame <f> -> <class>` lines (a
  line after a rollback replaces the later ones); with no scene line it falls back to every 10th frame. The
  instances must name each battle with the same I8 key (`battle <n> sum key`).
- **ch3 inputs (D21).** The sidecar logs `ch3_inputs -1` (xlive, not the sidecar, sees the VDP records), so the
  verdict takes xlive's `traffic ... ch3_inputs <n>` count, which runs over the process: a gate of 0 (every online
  battle is on GGPO), and `validity` with no traffic line. The records of the seconds after the last traffic line
  (every 10 s) are not in it.
- **Rollback only (ROLLBACK-ONLY, 2026-11-09).** There is no netcode to pick: no `netcode` in a scenario (the plan
  refuses one) and no `SFXT_ONLINE_ROLLBACK` in `sfxt.env`. M1 (`two-hub`, `two-pc`) is room -> lobby -> a rollback
  battle. The verdict fails a battle whose start line is not `netcode ggpo` (`i<n> battle <b> netcode`) and one the
  sidecar cancelled because its session could not open (`i<n> battle <b> cancelled`, from `net: online battle <b>
  cancelled (<why>)`). The native checksum lines are no longer read.
- **Bridge STATS per origin.** I7 applies a rule at its origin bridge, so each bridge's STATS are judged by the
  rules whose origin is that bridge's seat (`i<n> bridge` = seat n; the hub answers for `*`). A seat with an
  impairing rule and no STATS fails `seat <n> bridge stats`. One STATS line counts every link of its bridge, so a
  rule for one target seat (`0:delay=150`) gets a delay/loss band only with two members; with more it is info.
- **asym-150.** "One member 150 ms, the others 0", both directions through `to=` rules on the others (TEST_PLAN
  §4.2 and §5.5), per player count: it runs in `two-rollback`, `three-rollback-spect` and `four-rollback`. At two
  members it is the same as 150 ms everywhere by construction; it stays there knowingly as that duplicate.
- **Seats.** The hub seats instance n at n (`SFXT_SEAT`). In bridge mode the verdict uses the `online: seat`
  line and otherwise assumes join order equals instance order.
- **I10 seat lists** (`machines <seats> spectators <seats>`) have no fixed format in the plan. The verdict reads
  every number in the token, so `0,1` and `-` (none) both work. SC3 should print them that way.
- **Wall time.** The completion bound (≤ 1.5x the unimpaired run) needs a baseline. The harness records each
  battle's seconds in `results.json`, and the check runs once a cell has `baselineSeconds`. None has one yet.
- **Dependencies.** Live runs need SC1 (`SFXT_DATA_DIR`, the I10 sidecar lines, press.txt in the data folder)
  and XD (`xlive.log`, `xlive.dll` in the package). Until they merge, the sidecar writes to `%APPDATA%\sfxt` and
  every preflight `expect` times out. That is expected before M1.
- **First start and saves (UNLOCK, `docs/design/online/NOTICES.md`).** Every instance has its own Documents folder
  (`SFXT_DOCUMENTS=instance`: `<data>\documents`), filled before the launch from the save seed (`matrix.json`
  `saveSeed.dir`, or `-SaveSeed <dir>`), so every run starts from the same save, past the first start and its
  notices. `-SaveSeed none` starts from no save: the game's first start, which FLOW answers when the instance hosts or
  joins at boot (`notice:` lines). `Save-E2eSeed.ps1 -Run <run>` keeps such a run's Documents as the new seed.
- **Guide shots.** The `shot` step and `GameWindow.psm1` are the in-game picture side that the SHOTS todo reuses
  for the guides.
