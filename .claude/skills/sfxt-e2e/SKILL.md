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
