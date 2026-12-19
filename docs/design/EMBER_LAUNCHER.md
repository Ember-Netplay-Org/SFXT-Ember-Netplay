# The launcher's game folder, checks and save (as built, 2026-12-04)

Kate: "a set launch folder for first launch or something might be nice or if it errors it allows you to change it."
Kate, same day (notes/sfxt/SAVES_AND_VERSIONS.md): only the Community Complete PC Fix copy plays (a Steam copy is told
so); v1.2 plays online, v1.1 offline with one sentence saying so; Ember keeps its own save and asks before copying the
player's; nothing tells a player to download game files.

## Pages

The launcher's window (`src/ember/SfxtLauncherWindow`) is the library's launch window in SFxT Ember's red: the library's
`GameMenu` with the words on the left and the choices as cards on the right, keys, mouse and pads (the library's
`RecoveryController`), sized for the display's dpi. Pictures: `notes\sfxt\launcher-shots`.

| Page | Opens when | Rows |
|---|---|---|
| Folder: "Where is Street Fighter X Tekken?" | no folder is chosen (the first start), `--choose-game`, or Choose another folder | Game folder (the path; Select browses), Continue (only for a folder the game can start from), Close. Back: none on the first start, Close after `--choose-game`, the problem page when it came from there |
| Problem: the result's title | the folder check or a start fails (below) | Try again or Start offline (where a second try can help), Choose another folder, Close |
| Save: "Your Street Fighter X Tekken save" | before a start while the question was never answered and the player has a save (also when Ember made one meanwhile: Copy keeps it beside, `.before-copy`) | Copy my save, Start fresh, Close; a copy that fails stays on the page with its reason |

One window serves every page before a start and closes before the game starts. The focused card's words stand whole in
the pane on the left (the cards show their first line). The folder page checks each folder picked at once and says the result in one line (green, amber for offline, red). The
only suggestion it ever starts on is the launcher's own folder when SFTK.exe is beside it; no Steam library or registry
key is read.

## The one owner and where the choice is kept

`src/sfxt/GameChoice.hxx`: the folder chosen on the folder page, or `--game` for one start (`--remember-game` keeps it).
`src/sfxt/LauncherSettings.hxx` is what the launcher keeps in Ember's settings (`SFxTEmber\settings.json`, launcher
section): `gameDirectory` (the library's key, the one SF4 and SFV Ember keep) and `saveQuestion` (`unasked`,
`copied`, `fresh`). `game-folder.txt` is gone. A v1.1 copy gets the "This copy plays offline" page at every start, with
Start offline one click away (once per start of the launcher: not again after a page that already showed it). Through Beta 28 it was shown
once per folder (`offlineNoted`, now unread): a player who started offline once later met only "different version" in
the rooms, since no room gate closes online play to v1.1 (EMBER_DETERMINISM.md section 10).

## The checks: one typed result

`src/sfxt/GameCheck.hxx` `GameCheck`; every fact of a result (name, mood, playable, title, line, the start row's label) is
its row of `kResults`. The design's rows (SAVES_AND_VERSIONS.md 4C):

| Result | Row | Found by |
|---|---|---|
| `Ok`, `OkOffline` (v1.1) | 4 | the folder check: SFTK.exe, `patch` `resource` `stream`, the exe's hash and the data release by the patch manifest |
| `NoFolder` | - | nothing chosen |
| `FolderGone`, `NoGame` | 1 | the folder check |
| `NotTheGame` | 2, 4 | SFTK.exe without the data folders |
| `UnsupportedVersion` | 3 | the 2012 exe (manifest `supported: false`) |
| `SteamCopy` | Kate | a Steam build's hash |
| `CannotWrite` | 6 | Ember's data dir or its Documents cannot be written, or under 100 MB free |
| `WontStart` | 8 | CreateProcess or the xlive import redirect failed |
| `ExitedEarly` | 12 | the game ended before the sidecar's word |
| `ExeChanged` | 9 | the sidecar's word `exe-unknown` or `hooks-failed`: the launcher ends the game |

An SFTK.exe the manifest does not list passes the folder check: the sidecar knows the builds by their code. The sidecar's
word is `<data dir>\sfxt-start.txt` (`src/sfxt/StartSignal.hxx`), "<word> <process id>" written in DllMain; the launcher
takes only its own process's word.
Row 7 (another game running) and row 5 (Ember inside the game folder) keep their existing boxes.

## Ember's own save and language

- `src/sfxt/Documents.hxx`: the sidecar answers CSIDL_PERSONAL with `<data dir>\documents` for every player (was only
  with `SFXT_DOCUMENTS=instance`, which no longer exists: each e2e instance has its own data dir, so its own save, and
  the rigs' seeds stay where they were).
- `src/sfxt/FirstStart.hxx`: `NewestSave`, `CopySave`. Copy takes the save folder (into `1000100010001000`) and
  `config.ini` / `input.ini`, never writes the original, keeps Ember's own beside (`.before-copy`), and on a failure takes
  back what it made and puts Ember's own back. The silent
  `CarryOverSave` is gone. `Documents.hxx` `UsableRoot` is the one rule both sides use: a data dir the game cannot be
  given (too long, not in the ANSI code page) keeps the player's Documents and asks no question.
- A drop-in start (Install-DropIn, no launcher) uses Ember's own save too but asks nothing; the launcher's first start still
  asks (the answer, not Ember's save, decides), and Copy keeps the save the drop-in runs made beside it.
- `src/sfxt/net/VoiceLanguage.hxx` `SeedLanguage`: the launcher writes Ember's own `language.cfg` once into the overlay
  folder (`patch\overlay\language.cfg`) from the game folder's file, else the registry's Language value
  (`net/GameLanguage`, the one reader the fingerprint uses too); the sidecar's
  redirect (`patch/Redirect`) serves it at the game's `language.cfg`, so the game never reads the shared registry key and
  the fingerprint's `;voice=` reads the same file.
- Steam: no `SteamAppId` anywhere (launcher, drop-in).

## The game's own notices on a first start

Ember's own Documents start empty, so a new player meets the game's save question after Start at the title, and on
the first main menu the tutorial question and the unlock notices. Fast boot answers the known ones from one table
(`src/sfxt/FastBoot.hxx` `kNotices`, the ids and answers of NOTICES.md 3): Yes to creating the save (the game makes its
own), No to the tutorial, OK to the rest, each once its box is idle, logged as `fastboot: notice <id> answered`. Any
other box is the player's.

## Linux

`scripts/linux/install-linux.sh` looks for Community copies only (under `~/Games`, `~`, memory cards; Steam libraries are
never searched), names several and asks for `--game-dir`, refuses a Steam copy in plain words, and puts Ember beside the
game with the shortcut's own Proton prefix. `--entry game` and steam-shortcut.py's `locate` and `game-entry` are gone.

## Not built

- Ember's in-game Settings row for the folder: the library's Settings pages have no seam a game adds rows through.
- The library's launch window host (`ui/RecoverySurface`) is not split from its menu, so the window's Direct3D 9 host
  (window, device, frame, pads, folder box: about 180 lines) is written again here. The fix is a library change on
  `sfxt/lib`: a `ui::LaunchSurface` both `RunRecovery` and this window draw on. Not made here: this branch does not
  change the library.
- The launcher's own words are English only (SFxT Ember has an English overlay only); the library's words on the pages
  (Close, Select, Back, the version line) follow the interface language.
