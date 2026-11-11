---
name: sfxt-e2e
description: Run SFxT Ember end to end on this PC with one or more real game instances (Community Fix v1.1), drive the menus, put bots on the pads, impair the links, and judge the run from the logs. Use to test netplay, xlive, the bridge or the launcher with the actual game.
---
# End-to-end runs

Owner's rule: single-game runs go to the test PC (skill sfxt-testpc); DEV (this PC) runs a game only for two-player tests with the test PC, under the desktop lock. The one-PC multi-instance recipe below is for when the owner allows it.

## One-PC runs

## Game and test installs
- Reference install (never modify): `D:\GAMES\Street Fighter X Tekken PC Fix v1.1\Street Fighter X Tekken` (`SFTK.exe` fc1d9604; multi-instance is built in).
- Each instance runs from a junction copy: `D:\sfxt-re\tmp\e2e\inst<N>\` with junctions to `archive`, `patch`, `resource`, `stream` and copies of the small root files (see `D:\sfxt-re\Run-Sfxt.ps1` for the method), so logs/saves/configs stay apart. Saves: `docs/design/online/SAVES.md` (RX3) for the per-instance recipe.
- The harness is `scripts/e2e/Invoke-E2e.ps1` (E2H); prefer it over hand runs once it exists.

## Several games on the test PC (the usual multi-instance run)
- `scripts\e2e\Invoke-E2e.ps1 -Scenario testpc-2|testpc-3|testpc-4 [-Cell clean|hub-1way-100|hub-seats] -Package dist\sfxt-ember-<v>.zip -OutDir D:\sfxt-re\tmp\e2e-runs\<stamp>-testpc<n>`: 2-4 games on the test PC alone, each in its own game copy (`E:\GAMES\sfxt-bin\inst<n>`), windowed and tiled, through a hub there with impairment per destination seat. Recipe and clean-up: skill sfxt-testpc, "2 to 4 games on the test PC alone".
- Flows (hub: no bridge ticket, so not `host-two`): `host-room2|3|4` (create, wait for the joins, Ready), `guest-room` (seat 1: join, Ready, fight), `waiter-room` (seats 2-3: join, no Ready, watch). Run 20261109-1414-testpc4 r2: the Endless lobby goes on once two members are Ready; all members go to character select and the others watch the battle as GGPO spectators (`e2e: battle 1 start: members 4 machines 0,1 spectators 2,3`). `roleFlows` in matrix.json gives a role its own flows. Hub instances walk to the lobby through FLOW because `SFXT_SEAT` arms it (seat 0 host).
- Judge as below; with the hub, `hub.log` STATS answer for the impairment (a rule for one seat is info, not a band).
- Several runs: `scripts\e2e\Invoke-E2eMatrix.ps1 -Runs <scenario>/<cell>, ... -OutDir <dir>` packs them on the test PC (two two-game runs at once in instance groups a and b, 3-4 game runs alone, back to back) and ends with a summary table; `-DryRun` shows the plan and its estimated time. One run in a group: `Invoke-E2e.ps1 ... -Group a|b`. Details, locks and the per-cell match counts: skill sfxt-testpc, "Two runs at once, and a whole matrix".
- Flow steps beyond wait/expect/press/emit/shot/kill: `guard <log> <regex>` (a matching line, earlier ones too, fails the run at once) and `stop-after <n>` (a run of n battles, matrix.json `cells.<c>.matches`, default 1, or the scenario's `matchesByCell`, ends its flow there). Every e2e match is one round of at most 30 s (`SFXT_TEST_ROUNDS=1`, `SFXT_TEST_TIMER=30` in matrix.json env, I11; read only by the room host's direct create). See `scripts/e2e/flows/README.md`.

## Driving the game
- `SFXT_PRESS=1`: write a hex mask to `%APPDATA%\sfxt\press.txt` (per instance: the instance's APPDATA override) and the sidecar presses it on pad 0 for 6 frames. Bits: up 1, down 2, left 4, right 8, confirm 0x40, back 0x80, Start 0x4000. The title screen needs Start (0x4000), not confirm.
- Main menu default cursor is Arcade; Versus is one down; the online item is two down.
- Screenshots: `D:\sfxt-re\tools\game-drive.ps1 shot <file.png>` (focuses the game window; fails if another window is in front).
- Bots: `SFXT_BOT=1` (motion inputs, specials, supers, throws). Lab modes: `SFXT_LAB=N`, `SFXT_LAB_MISPREDICT=1`, `SFXT_LAB_STUBS=1`, `SFXT_LAB_RECORD=1` (start the replay recorder each round, as an online battle does; with `SFXT_EXTRA=1` the lab restores what netplay restores), `SFXT_LAB_EVERY=N` (frames between checks).
- Impairment: `SFXT_IMPAIR` / `SFXT_IMPAIR_SEED` (syntax in BUILD_PLAN I7).

## Judging a run (from `%APPDATA%\sfxt\sfxt.log` of each instance; formats in BUILD_PLAN I10)
- Pass: the match reached its result screen on every instance, `net: final sum` (older builds: `net: final frame`) checksums agree for every compared frame, no `DESYNC` line, stalls and rollback depth within the TEST_PLAN bounds.
- On a desync: `scripts\desync-diff.ps1 -Mine <a.log> -Theirs <b.log>`.
- Close every SFTK.exe when done (`Stop-Process -Name SFTK`).
