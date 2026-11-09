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
