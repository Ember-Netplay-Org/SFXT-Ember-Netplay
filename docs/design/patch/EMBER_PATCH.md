# The Ember SFxT Patch

Every Ember player should run the same gameplay data, whatever copy of SFxT they have. This document covers:

- which data is the target, and why;
- how a player's install reaches it without its exe or folder being changed;
- what Ember ships, and what it must not ship.

Background: [VERSIONS.md](VERSIONS.md) (what each copy holds) and [COMMUNITY.md](COMMUNITY.md) (what players use
and want).

## Decision: Ember SFxT Patch E2 = the Complete PC Fix v1.2 data (Beta 14 on)

The owner's decision (2026-11-21): the Community "Complete PC Fix" v1.2 (Psychoblue, Community Fix v1.2 / PC Complete
Edition v1.2, target `fix12`) is the only download, and from Beta 14 on the only game data Ember plays online.

- **What v1.2 changes against v1.1** (research `sfxt-pcfix12-2026-11-21`): the same `SFTK.exe` (13d70093) and the same
  gameplay files; four effect files: Cole's `resource\...\CMG\CMG.vfx.bvs` (same size) and `CMG.vfx.emz` (2 bytes
  smaller), Pandora as on PS3; Mega Man's new `patch\...\MGM\MGM.vfx.bvs` and `.emz` (charged-shot fire ring); and the
  opening movie renamed `xop_01_low.wmv` -> `xop_01.wmv` (the same bytes; E2 lists `xop_01.wmv` with a copy recipe from
  v1.1's name). The extra console colours come from the fix's own XLiveLessNess module, which Ember does not load:
  the sidecar adds them itself from Beta 14 (no data file; `ConsoleColours.cxx`, ADDRESSES.md "COLOURS"), so they are
  not part of the manifest.
- **v1.1 (`fix11`) is a known source, marked `outdated`**: the launcher names it ("Complete PC Fix v1.1 found: Ember
  needs v1.2 ...") and builds no overlay over it (the game plays its own data offline); online rooms are closed to it.
- **Outdated releases: where the refusal sits.** Local, not on the wire: when the manifest loaded and the game, as it
  reads its data, is an outdated release (`GameDataNames().update` not empty, so `RoomDataUpdate()`), the sidecar sets
  the room's `in.blocked` (RoomLink `Inputs()`, between the expiry and the save checks) to "This game is Complete PC Fix
  v1.1: update it to v1.2. Online rooms are closed to it until then; it still plays offline." That closes Create, Join,
  create-public, joining a listed room and the Public rooms list itself in both shells (the banner has its own kind,
  `GameData`; the Public rooms screen shows "Unavailable", so the list cannot be browsed either: game round on
  a2050de6). Online rooms are closed to v1.1 entirely; offline play works. The legacy room's `Open` and its status text, and `SFXT_ROOM=host|join` at boot ("online: SFXT_ROOM
  refused: ..."), apply the same rule. Ready is not gated (no outdated game can hold a seat). A manifest that does not
  load gives no `update`, so rooms stay open then (as the fingerprint falls back). Exempt, as lab paths: the F9 test
  match (`SFXT_NET_WINDOW=1`) and `SFXT_ROOM=hub` (the external hub seats xlive itself).
- **A remembered reference that holds v1.1** (an E1 `patch\reference.txt`) is forgotten at the launcher's next start,
  with a log line and a box once ("Your --patch-reference folder (...) has Complete PC Fix v1.1 data. Ember needs v1.2:
  start SFxT Ember once with --patch-reference <a Complete PC Fix v1.2 folder>."). A remembered folder that cannot be
  read (an unplugged drive) is kept.
- **The four effect files are `hashed`** (manifest field, set by `New-EmberManifest -Hashed fix11` on every content file
  whose v1.1 state is not the target's): the quick check hashes them, and their bytes count in `content=`, so a v1.1
  file never passes for v1.2 on its size. They stay class `content`, not `gameplay`: they select and draw effects and
  are not proven to be in the sim (research §5), and a refusal should say "content", not "gameplay". `gameplay=` is
  therefore the same for v1.1 and v1.2 (`d6fc72ac7b9d00da`), and `content=` tells them apart
  (v1.2 `40d7b35f8a023e16`, v1.1 `b69bceafc7852572`; `SfxtPatch fingerprint` on the two installs, 2026-11-21).
- **A reference folder is used only when it holds the target's release** (`Release()`: the hashed files): a v1.1
  folder is ignored with a log line, so an overlay never mixes releases.
- 3,287 files: 721 gameplay, 2,552 content (4 hashed), 14 media.

The section below is E1's decision, kept for its reasons (they hold for v1.2, a superset of v1.1).

## E1 (Beta 1 to 13) = the Community Fix v1.1 data

E1 is the game data (`patch\`, `resource\`, `stream\`) of the Community Fix v1.1 / PC Complete Edition v1.1, the
`fix11` folder of the census. Reasons:

1. **It is what the community plays.** The SFxT Discord moved to the Complete Edition in September 2026, and it
   is the only PC version with online play today (XLLN).
2. **It contains Steam's data.** For the 50 characters Steam has, every move file is byte-identical. Fix v1.1
   only adds:
   - the five PS3/Vita characters, with their own v2013 regulation data;
   - costume 03 for everyone;
   - UI;
   - the unlock flags.

   A Steam player moving to E1 loses nothing and plays the same Ryu.
3. **The exes do not matter for gameplay.** The Steam exe and the GFWL 1.4 exe have identical battle code
   (2,269 of 2,269 virtual functions). The sidecar supports both builds, so the exe stays whatever the player
   has.
4. **The rest are subsets or unsupported.**
   - Community patch 1.2 is a subset that E1 corrects (the costume fix, the new vitality values).
   - Retail 1.0 is pre-v2013, and the sidecar does not support it.

Version naming: `E1` was the first Ember data target; the Complete PC Fix v1.2 is E2, with a new manifest. The room
shows any mismatch through the fingerprint.

## What "lined up" means

The manifest (`patch/manifest.json`, generated by `scripts/patch/Build-EmberManifest.ps1`) lists 3,083 files.
Each entry has a path, size, SHA-256 and class:

| Class | Files | Meaning | Checked |
|---|---:|---|---|
| gameplay | 499 | every `.bac`/`.bcm` (moves, commands, all regulations) and `boot\game` (const.lua, arcade_const.lua, flow.emz), including those already identical everywhere | by hash, at every start; in the netplay fingerprint |
| content | 2,570 | what E1 adds or changes beyond gameplay: models, textures, voices, UI | by size at start, by hash with `verify` |
| media | 14 | movies | optional, never required |

For each file, the manifest also records:

- each known source's state: `target`, `absent`, or the {size, sha256} it has instead;
- copy recipes: the same bytes at another path of a source install;
- optional delta recipes.

A game is **lined up** when every gameplay and content file, read the way the game reads it (overlay first),
has the target hash. The room's fingerprint is `patch=ember-sfxt-patch-E2;gameplay=<FNV of every gameplay
file>;content=<FNV of every content file's size, and a hashed file's SHA-256>`. It is the same for a patched Steam install and a
Complete PC Fix v1.2 install; Fix v1.1 has the same `gameplay=` but another `content=` (its four effect files, above).

## Mechanism: an overlay the sidecar serves (chosen)

Two ways to get the target files to the game:

| | Overlay + file redirection (chosen) | One-time install into the game folder, with backup |
|---|---|---|
| Game folder | never written | target files written, originals backed up |
| Steam "verify files" / updates | no effect on Ember; Ember re-checks at the next start | Steam reverts the files; the backup goes stale |
| Playing without Ember | the plain game, as before | the patched data, even offline outside Ember |
| Two data sets side by side (E1 and E2, or one folder for Ember and one for XLLN) | one overlay folder per target | one at a time |
| Undo | delete the overlay | restore the backups, if intact |
| Risk | hooks on file APIs; a file read some other way would miss the overlay | partial copy or restore leaves a mixed folder |
| Proton/Deck | runs inside the prefix like the sidecar; no host file writes | writes into `steamapps/common` from inside Wine |

The overlay keeps the user's rule (the exe stays, and preferably nothing else in the game folder changes) and
needs no undo. The redirection has to be complete for the files the game reads:

- **Imports**: SFTK.exe has a static CRT and imports only `CreateFileA/W`, `FindFirstFile*`, `GetFileAttributesA`
  and `ReadFile` for files.
- **Middleware**: d3dx9 and the CRI middleware use the same kernel32 exports, so hooking the exports catches
  them all.

How it runs:

1. **Launcher** (`src/sfxt/Launcher.cxx`): before each start it runs a quick check (gameplay files hashed, the
   rest by size, about a second).
   - If anything differs, it builds the overlay in `<Ember folder>\patch\overlay` (below). Overlay files it keeps
     are checked the same quick way (gameplay files hashed, the rest by size), so a start does not rehash the
     whole overlay; `verify` hashes everything.
   - It passes the overlay to the sidecar as `SFXT_PATCH_OVERLAY`.
   - It logs the result. A game that still differs starts all the same, and the room says "Different game data".
2. **Sidecar** (`src/sfxt/patch/Redirect.cxx`, attached in `DllMain` before the build check): the overlay's
   `overlay.txt` index becomes a lookup table.
   - Hooks: `CreateFileW/A` (read-only opens of existing files only), `GetFileAttributes[Ex]W/A`,
     `FindFirstFileW/A` and `FindFirstFileExW` (exact names only). `FindFirstFileExA` is not hooked.
   - If the Detours commit fails, the table is emptied: the game then reads its own files, and so does the
     fingerprint.
   - A hooked call gets the overlay copy when the path is inside the game folder and listed. Every other call
     is unchanged.
   - Writes are never redirected.
   - Switches: `SFXT_PATCH=0` turns it off; `SFXT_PATCH_LOG=1` logs the first 200 served opens.
3. **Fingerprint** (`Room.cxx` → `patch::DataFingerprint`): every file is opened at its path in the game
   folder (the folder of the running exe) through the hooked file API, so it hashes exactly what the game reads:
   the overlay's copy when the hooks serve it, the game's own when they failed or `SFXT_PATCH=0`. The room
   compares what each game actually reads. It is computed once, on a thread the sidecar starts after the hooks
   attach, so the room screen's first frame does not wait for it (a caller that comes first waits for the same
   result).

Runtime evidence (this PC, 2026-11-08): the Steam exe (`e1b987b6`), started by the new launcher with an E1
overlay built for the real Steam install, logged:

```text
patch: SFTK.exe e1b987b6 (...), data steam, 3069/3083 files lined up
patch: 2619 files served from ...\ember\patch\overlay
patch: served patch\CMN\boot\game\const.lua <- ...\patch\overlay\patch\CMN\boot\game\const.lua
patch: served patch\CMN\ui\pre_battle\chara_select\chara_select_cluster_control.lua <- ...
patch: served resource\CMN\ui\subtitle\subtitle.emz <- ...
```

The game read E1's tables from the overlay through its title and intro. A screenshot of the select screen
with the new characters was not taken: another session's game instance took over the shared desktop.

### Where each target file comes from (overlay build)

`BuildOverlay` (C++, `src/sfxt/patch/Patch.cxx`; the same in `scripts/patch/sfxt_patch.py`) takes each file
it needs, in this order:

1. **The game already has it**: nothing to do.
2. **Copy**: the same bytes at another path of the player's own install. 97 files for a Steam player
   (shared epilogue subtitles, reused costume materials).
3. **Ember delta** (`patch/deltas/*.edl`) applied to the player's own file. The EDL1 format holds the base's
   size and SHA-256, the target's size and SHA-256, and COPY/ADD ops. Applying it refuses any other base and
   checks the result.
4. **Reference folder**: a folder the player names once (`--patch-reference`, remembered in
   `patch\reference.txt`), typically their own Complete Edition v1.1 copy. Only files with the exact target
   hash are taken from it.

Every file is written as `<name>.tmp`, hashed, then renamed. A wrong overlay file is deleted rather than
served. The overlay must not lie inside the game or the reference folder; the builder refuses it.

What a player reaches from where:

| Player has | Own files + Ember deltas | + a reference folder |
|---|---|---|
| Fix v1.1 / Complete Edition | already E1: no overlay needed | – |
| Steam | 99 of 2,619 missing files (copies, 2 deltas); the 12 DLC unlock flags in `resource\...\const.lua` | all of E1 |
| Steam + Community patch 1.2 | 98 of 2,619 | all of E1 |

The 2,374 new-content files (849 MB) are the five PS3/Vita characters, costume 03 and their UI. They are
Capcom's data, ported by the community, and no player-side file contains them. **Ember never ships them.** A
Steam-only player who has no Complete Edition copy cannot reach E1, and so cannot join rooms until their data
lines up: every character is allowed in every room, and rooms refuse a member whose gameplay-data fingerprint
differs (the owner's "Roster and unlocks" decisions, `docs/design/SFXT_ONLINE.md` on the online line).

## The shareable package: no game files

`scripts/patch/New-EmberPatchPackage.ps1` builds `dist/ember-sfxt-patch-<version>.zip` (E1: 345 KB). It also stages the
same files into the Ember zip from `scripts/package.ps1`. Contents:

| File | What it is | Why it is not game data |
|---|---|---|
| `SfxtPatch.exe` | the command-line patcher (detect, build, verify, fingerprint); Windows and Proton | Ember code (MIT) |
| `sfxt_patch.py` | the same for SteamOS/Linux (Python 3 standard library) | Ember code |
| `patch/manifest.json` | paths, sizes, SHA-256 hashes, classes, recipes | facts about files, not their bytes |
| `patch/deltas/resource.CMN.boot.game.const.lua.edl` (735 B), `patch.CMN.boot.game.const00.lua.edl` (709 B) | the 12 DLC unlock flags | **0 added bytes**: COPY ops only; the "default" text is copied from elsewhere in the player's own file |
| `PATCH_README.txt` | player instructions | – |

The package script enforces this. Before packing, it:

- hashes every packaged file against the census of every known install (Steam, 1.2, Fix v1.1, retail), and
  refuses if any matches;
- decodes every delta and refuses if one adds any bytes.

`New-EmberDeltas.ps1` prints each delta's added bytes for review when it makes them. Deltas carrying game
content are not made: for example, Fix v1.1's `patch\...\const.lua` against Steam's would carry the PS3
characters' tables.

The manifest also lists files the package does not contain, by hash only. The legal reading that hashes and
copy/delta recipes of the player's own files are not distribution of game data is ours, not a lawyer's (see
open questions).

## Exe: never written

The exe stays whatever the player has; every listed exe works with the sidecar. Nothing Ember ships writes into
the game folder. The GFWL 1.4 exe `13d70093` and Fix v1.1's `fc1d9604` differ only in the two XLLN quick-patch
bytes (multi-instance, spectator frames; VERSIONS.md), and the sidecar detects both as the same build
(`DetectBuild`: link time and the `System::Update` prologue, neither of which the bytes touch). Ember does not
need these bytes: its own netplay does not use GFWL spectating, and multiple instances are an in-memory patch
(VERSIONS.md, "In-memory patches").

## DLC licences: everything unlocked for everyone (decided)

The unlock flags in `const.lua` make the 12 DLC characters selectable. Costumes, colours and gems go through
licence checks in the exe, which differ by build:

- **Steam exe** (`DLC::LoaderSteam`): asks Steam. Since May 2025 the Steam build grants owners their DLC. Whether
  costume 03 and the console costumes are authorised there is **unverified**. It needs a run to the select screen
  and the costume picker on the Steam exe with the overlay.
- **GFWL exe without XLLN** (Ember's pure mode, `DLC::LoaderXenon`): the licences come from content packages
  enumerated through XLive (`XContentCreateEnumerator`, `XEnumerate`, `XContentCreate`, licence mask).
  - XLLN serves `XLiveLessNess\dlc\43430FA5\Pack_*` with `dlc_dat_99x.cfg` granting every licence.
  - Ember's own xlive.dll (the planned in-memory import redirect) must answer the same: the ten packs, each
    `Content\dlc_dat_99x.cfg`.
  - Those cfg files are text tables of `license = {1, n}` written for the community package. They hold no
    game content, but they are not ours either. Ember can generate equivalent ones itself (index 0..N, licence
    {1, n}) in its own data folder.
  - The work item belongs to Ember's xlive, not the patch.
- **Decided** (the owner's "Roster and unlocks", `docs/design/SFXT_ONLINE.md` on the online line): every DLC
  character, costume and colour is unlocked for everyone. Ember's xlive answers it on the GFWL exe.
- **Steam exe: not met yet.** It uses `DLC::LoaderSteam`, which Ember's xlive does not reach. Either the sidecar
  adds an in-memory, per-build licence answer for `LoaderSteam`, or a run (open item 1) proves that the select
  screen on the Steam exe with the overlay already offers the PS3/Vita characters and costume 03. Until then the
  owner's "everything unlocked" holds on the GFWL exe only.

Netplay does not need local licences to stay in sync: both sides build the match from the room's picks
(`ForceMatch`), and every picked asset is present after E1. Licences only decide what the select screen offers.

## Steam Deck / Proton

- **The sidecar and launcher** run in the game's Proton prefix, as Ember already does there.
  - `GetFullPathNameW` gives `Z:\home\deck\...` paths for both the game and the overlay.
  - Wine opens files case-insensitively, so the redirect's lower-case lookup is enough.
  - BCrypt SHA-256 is in Wine.
  - Nothing needs admin rights. All writes go under the Ember folder.
- **`SfxtPatch.exe`** runs under Proton, e.g. `protontricks-launch --appid 209120 SfxtPatch.exe ...`. Players
  rarely need it, because the launcher builds the overlay at start.
- **`sfxt_patch.py`** is the native SteamOS tool for detect, build and verify.
  - It finds the game through `~/.local/share/Steam`, `~/.steam` and `libraryfolders.vdf` (SD cards).
  - It resolves every game path case-insensitively, since Linux file names are case-sensitive and the game's
    paths are Windows paths.
  - It writes the same `overlay.txt`, which the sidecar under Proton serves.
  - The integration test runs it against the same copies as the C++ tool, and it builds an overlay the C++
    `verify` accepts.
- **Not yet run on the Deck itself**: it was unreachable for this whole session. To do: census of
  `~/Games/sfxt-community-bin` (read-only), `sfxt_patch.py detect`, then a launcher start with the overlay.

## Tests

| Test | What | Result (2026-11-08) |
|---|---|---|
| `scripts/patch/Test-EmberPatchNative.ps1` (CI; CMake `SfxtPatchTest`) | C++ core on made-up files: keys, SHA-256 vectors, delta round trips and refusals, manifest parsing, detection, overlay build (copy/delta/reference, refusal inside the game, damaged overlay file rebuilt), redirect lookup (case, slashes, relative paths, wildcards), fingerprint follows the overlay, the sidecar's fingerprint reads the game's paths (index set, no hooks: the game folder's data), quick rebuild (kept by size, gameplay always hashed) | 62 passed, 0 failed |
| `scripts/patch/tests/EmberPatch.Tests.ps1` (Pester, CI) | inventory compare, file classes, manifest build (states, copy recipes, the 1.2-on-Steam overlay source), detection on made-up installs, the committed manifest's integrity | 13 passed, 0 failed |
| `scripts/patch/tests/Test-EmberPatchIntegration.ps1` (by hand, needs the installs) | copies of Steam, Steam + 1.2 and Fix v1.1 (each copy: the exe and every manifest-named file) | 24 passed, 0 failed |

The integration checks in detail:

- **Detection**: each copy is named correctly (C++ and Python agree). Steam: 450/3,083 files lined up; 1.2:
  451; Fix v1.1: 3,083.
- **Own files only**: 97 copies and 2 deltas (Steam); 2,520 files still missing.
- **With the Fix v1.1 copy as reference**: 0 missing.
- **`verify`** hashes everything, in C++ and in Python: 499/499 gameplay files, all content lined up.
- **Fingerprint**: one value for all three copies (`gameplay=932d2b9d51cdbeac`), and a different one for
  unpatched Steam.
- **Python-built overlay**: accepted by the C++ `verify`.
- **Fix v1.1**: needs no overlay.
- **Overlay inside the game folder**: refused.
- **No writes**: no copy's files changed, and the installs are untouched.

Also checked: the full Ember build (sidecar, launcher, SfxtPatch) compiles against the pinned ember submodule.
The real Steam game started with the overlay and read the overlay's `const.lua` (above).

## Regenerating

```powershell
Import-Module scripts\patch\EmberPatch.psm1
Get-SfxtInventory -Root '<install>' | Export-Csv F:\sfxt-re\tmp\ember-patch\census\<id>.csv   # per install
scripts\patch\Build-EmberManifest.ps1          # patch\manifest.json (E2: steam, cp12, fix11, fix12.csv)
scripts\patch\New-EmberDeltas.ps1              # patch\deltas (review the printed added bytes)
scripts\patch\Test-EmberPatchNative.ps1; Invoke-Pester scripts\patch\tests\EmberPatch.Tests.ps1
scripts\patch\tests\Test-EmberPatchIntegration.ps1
scripts\patch\New-EmberPatchPackage.ps1        # dist\ember-sfxt-patch-E2.zip
```

## Open items

1. **The select screen on the Steam exe with E1**: are the PS3 characters and costume 03 offered (licences),
   and do they load and fight? A runtime check is still needed (the redirect itself is proven). The same check
   is needed on the GFWL exe without XLLN.
2. **DLC licences in Ember's xlive** for the GFWL exe (XContent enumeration of generated licence packs), and on
   the Steam exe a per-build in-memory answer for `DLC::LoaderSteam` unless item 1 shows it is not needed ("DLC
   licences").
3. **Wildcard enumeration** (`FindFirstFile("dir\*.x")`) is not merged with the overlay: the hook serves exact
   names only. The game's known wildcards are on the DLC content drive (`dlc_dat_*.cfg`, `dlc_*.emz`,
   `\Content\*.*`), not in the game folder. Watch the redirect log for misses.
4. **Steam Deck**: census, `sfxt_patch.py` on SteamOS, a Proton start with the overlay.
5. **Skeleton and motion data in the sim?** The five new characters' `battle\chara\*\*.ema`, `.emo` and `.bvs`
   files are class `content` (`Get-SfxtFileClass` in `EmberPatch.psm1`: size-checked, size-fingerprinted). If
   bone positions from them drive hit detection, two players with different bytes at the same size would
   desync. The test that settles it: frame-step one move with a modified `.ema` and compare the hitbox
   positions with the unmodified run (or the SF4 Ember BAC evidence for the same engine). Only if it affects the
   sim, reclass them as gameplay (a new fingerprint, fine before release; about 60 MB more hashing).
   Done for the battle voice cue sheets (Beta 14, F-b13-2): every character's `<CHR>_CV_E/J.acb` and
   `<CHR>_CV2_E/J.acb` (222 files, 212 MB; not the AWBs, which hold only the audio) are class `gameplay`, because
   their CueTables time the voice stubs in the sim (Beta 13). The 202 base-roster ones were added with the Steam
   install's hashes, which equal the Fix v1.1 zip's (checked file by file; Community patch 1.2 changes no sound
   file); the 20 new-character ones were `content` before. Room protocol 4.
6. **Game fixes to prototype next** (COMMUNITY.md): a "default gems" room rule, a borderless window, pad
   remapping for Select/Start. Spectating in Ember instead of GFWL's.

## Open legal and compatibility questions

- **Hashes and recipes**: is shipping a manifest of hashes, and copy/delta recipes that rearrange the player's
  own files, fine with Capcom? We believe so (no Capcom bytes are distributed), but it has not been checked by
  counsel.
- **Unlocking paid DLC** (characters, costumes) for players who never bought it, in a game that has not been
  for sale since 2021. Decided by the owner: everything unlocked for everyone, as the Complete Edition does,
  until Capcom acts on the game. Not checked by counsel.
- **The Complete Edition as the reference**: Ember tells players to point at a copy they have. Ember does not
  link or host it; it is a password-protected full game folder of unclear status.
- **Redirect coverage**: a future data file read through another API (memory-mapped files, `NtCreateFile`)
  would bypass the overlay. The fingerprint reads through the hooked `CreateFileW`, so it would still read the
  overlay's copy and hide the mismatch;
  the redirect log is the check.
- **XLLN side by side**: players who also play on XLLN keep their folder unchanged. An Ember overlay does not
  affect XLLN runs.
