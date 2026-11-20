# Portable folder: start the game itself (drop-in)

An option next to the launcher, not the default install: in a portable folder, starting `SFTK.exe` the usual way
(Explorer, a shortcut, Steam's non-Steam game entry) starts SFxT Ember, as XLiveLessNess did. There is no launcher and
no renamed exe. Ember's `xlive.dll` sits in the game folder in place of XLiveLessNess's and brings Ember up by itself.
XLiveLessNess stays installed beside it.

```
<root>\Street Fighter X Tekken\SFTK.exe      the game, unchanged
<root>\Street Fighter X Tekken\xlive.dll     Ember's
<root>\Street Fighter X Tekken\xlive.xlln.dll  XLiveLessNess's, kept (uninstall puts it back)
<root>\Street Fighter X Tekken\ember.ini      EmberDir=..\SFxT Ember
<root>\Street Fighter X Tekken\XLiveLessNess\  untouched; Ember's xlive.dll reads the DLC packs from its dlc folder
<root>\SFxT Ember\                           the release zip (SfxtSidecar.dll, GGPO.dll, sfxt-bridge.exe, ...)
<root>\SFxT Ember\data\                      logs and Ember's settings (Portable=1)
```

With `Enabled=0` in `ember.ini` the game runs on Ember's own `xlive.dll` without the rest of Ember. To play on
XLiveLessNess again, uninstall the drop-in (below).

## Before you install

- **The game exe:** a build Ember supports (the Community Fix v1.1 `SFTK.exe`, or the GFWL retail 1.4 one; the
  installer checks it against `patch\manifest.json`).
- **The game data lined up** with the Ember SFxT Patch. The launcher lines it up at every start; the drop-in start has
  no launcher, so it must be lined up once beforehand. The installer runs `SfxtPatch verify` and refuses when it is
  not. To line it up, from the Ember folder:
  ```
  SfxtPatch.exe build --game "<root>\Street Fighter X Tekken"
  ```
  (add `--reference "<a Complete Edition v1.1 folder>"` when it reports files missing), or start the game once with
  `sfxt-ember-launcher.exe --game "<root>\Street Fighter X Tekken"`. The overlay goes to `SFxT Ember\patch\overlay`;
  the game folder is not written. Do it again after changing the game's files.
- **One release:** the Ember folder's `xlive.dll` and `SfxtSidecar.dll` must come from the same release (the installer
  and the start both check it).
- **No compat stub needed:** a portable folder has no `sfxt_xlive_compat.dll`, so it needs an Ember release whose
  `xlive.dll` answers every offline call itself. The installer refuses an older one (it would stop the game from
  starting).
- **The Visual C++ 2015-2022 runtime (x86)**, as for the launcher (Proton has its own).

## Install, update, remove

Run from the Ember folder (Windows PowerShell or PowerShell 7). Without `-Force` it only prints what it would do:

```powershell
cd "<root>\SFxT Ember"
powershell -ExecutionPolicy Bypass -File .\Install-DropIn.ps1            # the plan
powershell -ExecutionPolicy Bypass -File .\Install-DropIn.ps1 -Force     # do it
```

It (each step printed first):
- undoes an older "stub" install (a 67 KB `SFTK.exe` that started `SFTK.game.exe`): deletes the stub and
  `SFTK.game.exe.cfg`, renames `SFTK.game.exe` back to `SFTK.exe`, once `SFTK.game.exe` is a game exe the manifest
  knows;
- renames XLiveLessNess's `xlive.dll` (told by its version information) to `xlive.xlln.dll`. Nothing else of
  XLiveLessNess is touched: not its `XLiveLessNess\` folder, not its other files. An `xlive.dll` that is neither Ember's
  nor XLiveLessNess's is kept as `xlive.pre-ember.dll`;
- copies Ember's `xlive.dll` into the game folder and writes `ember.ini`.

Run it again after unpacking a newer release over the Ember folder (keep `data`): it updates the game folder's
`xlive.dll` and keeps `ember.ini`. `-Uninstall -Force` removes Ember's files from the game folder (`xlive.dll`,
`ember.ini`) and renames `xlive.xlln.dll` (or `xlive.pre-ember.dll`) back to `xlive.dll`: the game runs on
XLiveLessNess again.

### Repair after an older drop-in

Drop-ins up to 1.0.0-beta.13 removed XLiveLessNess: they deleted its `xlive.dll` and the `XLiveLessNess\` folder, and
moved the DLC packs to `SFxT Ember\dlc`. Install and uninstall now move `SFxT Ember\dlc` back to
`XLiveLessNess\dlc` when that folder is missing (the step says `repair:`). When both exist, both are kept and it says
so; Ember reads `XLiveLessNess\dlc`. Run it from the Ember folder as above; an Ember folder inside the game folder
(`EmberDir=SFxT Ember`) is found too. The other deleted XLiveLessNess files do not come back: to play without Ember,
reinstall XLiveLessNess from its own package (keep the `dlc` folder).

## ember.ini

```ini
# The Ember folder, relative to the game folder, or absolute.
EmberDir=..\SFxT Ember
# 1: logs and settings in <EmberDir>\data; 0: %APPDATA%\sfxt.
Portable=1
# 0: the game on Ember's xlive.dll without the rest of Ember (no rooms, no rollback).
Enabled=1
```

A line is `KEY=VALUE`; a line starting with `#` or `;` is a comment (not after a value). Keys are not case-sensitive.

`sfxt.env` in the Ember folder is read as the launcher reads it (one `KEY=VALUE` per line, for settings such as
`SFXT_FAST_BOOT=0`). Unless it or the environment sets them, the start sets `SFXT_DATA_DIR=<EmberDir>\data`
(Portable=1), `SFXT_FAST_BOOT=1`, `SteamAppId`/`SteamGameId=209120`, and puts the Ember folder first on `PATH`.

## What happens at a start

1. Windows loads `SFTK.exe` and its DLLs, Ember's `xlive.dll` among them. Its `DllMain` (under the loader lock, so
   it only looks) finds `ember.ini` beside it, checks that `SFTK.exe` imports `xlive.dll` (this is the process's
   start), that the launcher did not start the game (`SFXT_LAUNCHED`) and that no sidecar is loaded, and writes a jump
   to its own stub over the first 5 bytes of the exe's entry point, keeping the originals.
2. Once every DLL is up, the loader calls the entry point: the stub runs before any game code. It puts the 5 bytes
   back, reads `ember.ini` and `sfxt.env`, sets the environment above, checks that `SfxtSidecar.dll` is this
   `xlive.dll`'s version, loads it (`LoadLibraryExW` with the altered search path, so its GGPO, sentry, spdlog, fmt
   and zlib1 come from the Ember folder), and goes on to the game's entry point as if nothing happened.
3. The sidecar's `DllMain` runs as under the launcher: before the game's own start code.

Anything that goes wrong (no Ember folder, no sidecar, another version, `Enabled=0`) starts the game on Ember's plain
`xlive.dll`, without a message. `xlive.log` in the data folder says why, in its first lines:

```
[0] xlive: drop-in: SFTK.exe's entry point redirected (ember.ini in F:\...\Street Fighter X Tekken)
[0] xlive: drop-in: Ember folder F:\...\SFxT Ember (portable)
[0] xlive: drop-in: set SFXT_DATA_DIR=F:\...\SFxT Ember\data
...
[0] xlive: drop-in: SfxtSidecar.dll 1.0.0-beta.2 loaded from F:\...\SFxT Ember
```

What the launcher does that the drop-in start does not: the per-start patch check and overlay build (above), the
copy of the sidecar it injects (`SfxtSidecar.run.dll`), waiting for the game to end (a Steam shortcut to the launcher
shows the game as running; one to `SFTK.exe` does that anyway), and the note for a game that crashed before the crash
reporter was up.

## Steam Deck / Proton

Same layout; add `SFTK.exe` as a non-Steam game (or keep the existing entry) with Proton. Wine loads a game folder's
own `xlive.dll` (it has no built-in one), and the start does not depend on how Wine calls the entry point: it patches
the code at that address, not the image header, and tells the process start by the exe's import of `xlive.dll`, not by
`DllMain`'s `lpReserved`. Not yet tried on the Deck (see BUILD_PLAN DROPIN).

## Testing

`scripts\portable\Invoke-DropInBoot.ps1 -Zip dist\sfxt-ember-<version>.zip` (from DEV) puts a junction copy of the test
PC's game and the zip in this layout under `E:\GAMES\sfxt-bin\dropin`, installs the drop-in, starts `SFTK.exe` from a
scheduled task in the console session and passes when `xlive.log` says the sidecar loaded and `sfxt.log` reaches the
main menu (`-DryRun` prints the remote scripts).
