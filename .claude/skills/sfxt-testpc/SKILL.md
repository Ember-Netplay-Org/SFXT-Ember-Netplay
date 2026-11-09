---
name: sfxt-testpc
description: Deploy an SFxT Ember build to the second Windows test PC (FRACBAKRTX, fraccie@192.168.0.189), start the game there in the signed-in desktop session, read its logs, and run two-PC matches against this PC. Use for any 2-machine test.
---
# The test PC

- Host `fraccie@192.168.0.189` (FRACBAKRTX), Windows, login shell PowerShell, user signed in at the console. Its firewall is on.
- Reach it from PowerShell on this PC through WSL's SSH key (Windows' own key is not authorized):
  ```powershell
  $script | wsl -e ssh -o BatchMode=yes fraccie@192.168.0.189 "powershell -NoProfile -Command -"
  ```
  Pipe the remote PowerShell over stdin; do not nest quotes through three shells.
- Copy files: `wsl -e scp -o BatchMode=yes <wsl path> fraccie@192.168.0.189:E:/GAMES/sfxt-bin/<dir>/` (this PC's `C:\` is `/mnt/c/` in WSL).
- Game: `F:\Street Fighter X Tekken Rollback ALPHA\Street Fighter X Tekken\SFTK.exe` (fc1d9604). Also present: Steam `E:\GAMES\Street Fighter X Tekken` (e1b987b6) and retail 1.0 `E:\GAMES\Street Fighter X Tekken Skidrow`. Never modify them.
- Ember builds go to `E:\GAMES\sfxt-bin\<build>\`.
- Starting the game must happen in the console session (ssh has no desktop): register and start a scheduled task with an Interactive principal, as `C:\Users\FRaccie\source\repos\ember-build\lab\sfxt-testpc.sh` does:
  ```powershell
  $a = New-ScheduledTaskAction -Execute 'E:\GAMES\sfxt-bin\<build>\run.cmd'
  $p = New-ScheduledTaskPrincipal -UserId fraccie -LogonType Interactive
  Register-ScheduledTask SfxtRun -Action $a -Principal $p -Force | Out-Null; Start-ScheduledTask SfxtRun
  ```
  `run.cmd` sets the env (`set SFXT_...=...`) and starts the launcher with the game path.
- Logs: `%APPDATA%\sfxt\sfxt.log` there (`C:\Users\fraccie\AppData\Roaming\sfxt\`). Stop: `Stop-Process -Name SFTK -Force`.
- The machine is used by a person: close the game when done and leave no scheduled task running.

## Lock and use
- The test PC is where single-game tests run (owner's rule); DEV (this PC) only joins it for two-player tests.
- Before starting a game there, take `D:\sfxt-re\tmp\testpc.lock` on DEV (`New-Item -ItemType File ... -ErrorAction Stop`; retry every 30 s if it exists) and delete it when the game is closed. A 2P test takes both `testpc.lock` and `desktop.lock`.
- Deploy a build: copy `out\sfxt\*` (launcher, sidecar, Ember xlive.dll, compat stub if needed), `out\bridge\release\sfxt-bridge.exe` and the package files to `E:\GAMES\sfxt-bin\<build>\` with scp; the game copy there is a junction copy of `F:\Street Fighter X Tekken Rollback ALPHA\Street Fighter X Tekken` made once under `E:\GAMES\sfxt-bin\game\`.
- Firewall: the test PC's Private profile blocks inbound UDP for any program without a rule, and its rules name a program by path. The bridge must run from a fixed path for LAN paths to come up direct from the first packet: the e2e harness deploys to `E:\GAMES\sfxt-bin\e2e\bin\i<n>\` and keeps the one rule `SfxtEmberBridgeE2e-i<n>` (inbound UDP, Private, that `sfxt-bridge.exe`; the owner allowed it). A bridge run from elsewhere still reaches DEV but starts on the relay until hole punching finds the LAN. Bridge-only LAN check (no game): `scripts\tests\bridge-lan-direct.ps1`.
- Bring logs back with scp into `D:\sfxt-re\tmp\e2e-runs\<stamp>-<name>\testpc\`.

## 2 to 4 games on the test PC alone (multiplayer with network delay)
- Harness: `scripts\e2e\Invoke-E2e.ps1 -Scenario testpc-<n> [-Cell clean|hub-1way-100|hub-seats] -OutDir D:\sfxt-re\tmp\e2e-runs\<stamp>-testpc<n>` (n = 2, 3, 4). It takes `testpc.lock` on DEV (no `desktop.lock`: nothing runs on DEV, and DEV's own game is not checked), and removes the lock, its tasks and the remote run folder at the end. Never start the game on DEV for this.
- Game: only the Community Fix v1.1 full install `F:\Street Fighter X Tekken Rollback ALPHA\Street Fighter X Tekken` (fc1d9604; multi-instance built in; imports no steam_api.dll, so no Steam is needed: the launcher with `--game` never looks for or waits on Steam). Never written to. Instance n runs from `E:\GAMES\sfxt-bin\inst<n>\` (n from 0), made on the first run by `Test-E2eRemotePreflight` (`Get-E2eGameCopyScript`): junctions `archive`, `patch`, `resource`, `stream`, `XLiveLessNess\dlc` (the DLC packages Ember's xlive reads) and copies of `SFTK.exe`, `SFTK.exe.cfg`, `SFTK.exe.cat`, `default_input.ini`, `GameuxInstallHelper.dll`, `GDFSFTK.dll`, `xlive.dll`, `sfxt_xlive_compat.dll` (matrix.json `machines.testpc.instances`). An existing copy is kept and checked.
- Per instance: package in `E:\GAMES\sfxt-bin\e2e\bin\i<n>`, `SFXT_DATA_DIR` = `E:\GAMES\sfxt-bin\e2e\<run>\i<n>\data` (logs), its own Documents (`SFXT_DOCUMENTS=instance`, seeded from `D:\sfxt-re\tmp\e2e-seeds\past-unlock`: past the first start and every UNLOCK notice) plus `scripts\e2e\config-windowed.ini` as its `config.ini` (windowed 1280x720), port base B = 17000 + 100n (I4), `SFXT_SEAT=n`, `SFXT_LINK_PORT=16900`, `SFXT_ROOM=hub`, fast boot, Ember xlive through the launcher redirect, `SFXT_ONLINE_ROLLBACK=1`.
- Console session: one scheduled task per game (`SfxtE2e<n>`, Interactive principal) plus its shot agent (`SfxtE2eShot<n>`, headless), which also moves the game's window to its tile (2x2 at 1280x720 on the 5120x1440 screen: i0 0,0 · i1 1280,0 · i2 0,720 · i3 1280,720). The hub runs there too: task `SfxtE2eHub` runs `HubRun.ps1`, which holds `sfxt-bridge hub --link 16900 [--impair <cfg> --seed <n>]` and closes its stdin at the end, so `hub.log` has STATS.
- Delay: the hub impairs at the hub per destination seat (I7 `<seat>:delay=..,jitter=..,loss=..`). `hub-1way-100` = `1:delay=100` (seat 0 -> seat 1 is 100 ms late, the way back is not); `hub-seats` = seats 1, 2, 3 get 50/100/150 ms (+5/10/15 jitter, 1 % loss) on what they receive. Another config: a cell in matrix.json.
- Logs: one ssh round trip a second mirrors every game's logs (all instances in one call); at the end every `i<n>\data` and `hub.log` come back to the run folder.
- Measured with four games (2026-11-09, i9-12900KS 16C/24T, RTX 3080 Ti, 64 GB, 5120x1440): each SFTK ~1.0-1.2 cores, 170-330 MB; whole machine ~28 % CPU, GPU 22-38 %, 1.3-1.6 GB VRAM, ~41 GB RAM free; battle frames slowest 10-20 ms, no hitch lines. Room for more games; the shared screen (2x2 at 1280x720 uses half of it) and the harness's one ssh round trip a second are the practical limits.
- Clean-up check by hand: `Get-Process SFTK, sfxt-bridge`, `Get-ScheduledTask SfxtE2e*` on the test PC must be empty after a run.
