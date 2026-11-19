# SFxT PC versions: census and diff (2026-11-08)

What is on disk in each copy of Street Fighter X Tekken we have, how the copies differ, and what that means
for the Ember SFxT Patch ([EMBER_PATCH.md](EMBER_PATCH.md)). Every number comes from a full inventory
(path, size, SHA-256 of every file) made with `scripts/patch/EmberPatch.psm1` `Get-SfxtInventory`. The
inventories are reproducible and too large to commit: `D:\sfxt-re\tmp\ember-patch\census\<version>.csv`,
plus `diff-steam-fix11.csv`. `patch/manifest.json` is the committed, condensed form: every file that matters,
with each version's state.

## The versions

| Id | Copy | SFTK.exe (SHA-256) | Link time (UTC) | GFWL title version | Sidecar build |
|---|---|---|---|---|---|
| `steam` | `D:\SteamLibrary\steamapps\common\Street Fighter X Tekken` (test PC `E:\GAMES\...`) | `e1b987b6…` 14,512,672 B, SteamStub 3.1 | 2013-04-05 09:16:43 (0x515E967B) | 0x10000483 | Steam |
| `cp12` | `D:\sfxt-re\extract\community-patch-1.2\app` (files that go on top of a Steam copy) | `13d70093…` 14,295,096 B, GFWL retail "1.4" | 2013-04-05 08:18:31 (0x515E88D7) | 0x10000482 | Community Fix v1.1 |
| `fix11` | `D:\GAMES\Street Fighter X Tekken PC Fix v1.1\Street Fighter X Tekken` (test PC `F:\Street Fighter X Tekken Rollback ALPHA\...`) | `fc1d9604…` = `13d70093` + 2 bytes | as cp12 | 0x10000482 | Community Fix v1.1 |
| `retail` | `D:\GAMES\Street Fighter X Tekken Skidrow` (comparison only) | `cfd1fe88…` 13,892,968 B, retail 1.0.0.0 | 2012-03-28 | 0x10000082 | none (not supported) |

Other exes on this PC, all derived from the Steam one: `SFTK.dbg.exe` `a192450d…` (Steamless output with ASLR
off, by the RE workspace), `SFTK.ember.exe` `a0e38988…` (that plus the SteamAPI_Init startup-gate byte,
`D:\sfxt-re\LOCAL-PATCHER.md`), the Steamless output `662b50cd…`. All are listed in the manifest so the
detector names them; none is shipped or needed.

Test PC copies (inventoried over SSH, 2026-11-08): file for file the same sizes as the local copies, and the
same SHA-256 for every root file, `patch\`, `resource\CMN\boot\` and the XLLN folder. The test PC's Skidrow copy
also has `SFTK.ember.exe` (a0e38988). The Steam Deck (`~/Games/sfxt-community-bin`) was not reachable during
this census (no route to 192.168.0.178); see "Steam Deck" below.

### Tree digests

SHA-256 over the sorted `path<TAB>sha256` lines of each tree (first 16 hex digits):

| Version | Tree | Files | Bytes | Digest |
|---|---|---:|---:|---|
| steam | (root) | 11 | 52,712,065 | 404adc6f3be9f019 |
| steam | archive | 1 | 22 | 695205f4e757969a |
| steam | patch | 432 | 16,406,474 | 2ba383b8f80d1f8e |
| steam | readme | 11 | 87,626 | b609b97ab97ce117 |
| steam | resource | 13,789 | 2,526,442,818 | adbe619416a6a354 |
| steam | stream | 187 | 3,693,148,317 | 19b91fdbe688a436 |
| steam | support | 161 | 182,101,287 | bc703c9dcd9e789b |
| steam | bak, synclogs | 4 + 9 | | earlier Ember test files (not the game's) |
| cp12 | (root) | 6 | 14,650,863 | 592f2c1975917b80 |
| cp12 | patch | 3 | 168,424 | 7e197b79582eb0c7 |
| fix11 | (root) | 22 | 78,873,447 | 83ddd05c2e8f185b |
| fix11 | archive | 1 | 22 | 695205f4e757969a |
| fix11 | patch | 477 | 22,852,377 | b12dbadccd13dc73 |
| fix11 | readme | 11 | 87,626 | b609b97ab97ce117 |
| fix11 | resource | 16,215 | 3,249,343,210 | b7b6d336831d98d8 |
| fix11 | stream | 205 | 4,063,568,043 | 9662599290254c7a |
| fix11 | XLiveLessNess | 51 | 81,260,728 | 1f3d6d1a8f53feff |
| retail | (root) | 7 | 23,096,128 | cf2b03f23850aac8 |
| retail | archive | 1 | 22 | 695205f4e757969a |
| retail | patch | 1 | 33,528 | 4209ef41c8c39da9 |
| retail | readme | 11 | 87,626 | b609b97ab97ce117 |
| retail | resource | 10,392 | 2,119,584,255 | 819be5da3b9fbe38 |
| retail | stream | 151 | 3,128,213,223 | dfe775b583343529 |

`archive` (one 22-byte file) and `readme` are the same everywhere.

### Root files

| File | steam | cp12 | fix11 | retail |
|---|---|---|---|---|
| SFTK.exe | e1b987b6 | 13d70093 | fc1d9604 (+ `SFTK.exe.before-no-xlln` = 13d70093, `SFTK.exe.pre-v2` = fc1d9604) | cfd1fe88 |
| SFTK.exe.cfg (GFWL Liveconfig) | f73681f0: titleversion 10000483, xlive target 3.5.88.0 | 7798d148: 10000482, 3.5.92.0 | 7798d148 | 5d648c0d: 10000082, 3.5.88.0 |
| SFTK.exe.cat (signed catalog) | 13690f7e | – | 3584c978 | acd6deb3 |
| default_input.ini | 67fae3a3 (548 B, two pads) | 67fae3a3 | 67fae3a3 | 06cfc673 (275 B, one pad) |
| GDFSFTK.dll (Games Explorer data) | c97143f6 | – | c97143f6 | c97143f6 |
| xlive.dll | b332a5bd 31,744 B: Capcom's offline stub (May 2025 GFWL removal) | `XLive.dll` dbbe1bfa 51,200 B (2012, a GFWL replacement) | 1f34d4d6: an earlier Ember adapter; XLLN is `xlive.dll.xlln-original` 62b27d0d 1,871,360 B; the stub again as `sfxt_xlive_compat.dll` | – (needs the real GFWL) |
| steam_api.dll | b537ed9f | – | – | – |
| dinput8.dll / dinput8.asi | – | dec42fa9 131,584 B (2014, ASI loader) / dd7f4bac 172,032 B (2016, the mod) | – | – |
| GameuxInstallHelper.dll, GDFInstall.exe | – | – | 72f85250, 67f603b3 | same |
| Others | installscript.vdf, steam_appid.txt ("209120"), `support\` (DirectX Jun2010, vcredist x86, Gfwlivesetup35.exe) | | Ember test files: GGPO.dll, SfxtLauncher.exe, SfxtSidecar(.run).dll, sfxt-bridge.exe, README.txt, SFTK.no-xlln.patch.json, xlive.lib/.pdb; `bin\` empty | |

The `fix11` folder is not a pristine Complete Edition: earlier Ember work replaced its `xlive.dll` and added
test files (all recorded in `SFTK.no-xlln.patch.json`). Its game data (`patch`, `resource`, `stream`) is
untouched, as the test PC's separate copy confirms.

## Diff matrix

Per top-level tree, files with the same hash / different hash / only on one side (paths compared
case-insensitively):

| | same | changed | only in A | only in B |
|---|---:|---:|---:|---:|
| **steam (A) vs fix11 (B)**: patch | 427 | 5 | 0 | 45 |
| resource | 13,615 | 162 | 12 | 2,438 |
| stream | 185 | 1 | 1 | 19 |
| root | 2 | 4 | 5 | 16 |
| **steam (A) vs retail (B)**: patch | 1 | 0 | 431 | 0 |
| resource | 10,149 | 243 | 3,397 | 0 |
| stream | 151 | 0 | 36 | 0 |
| **fix11 (A) vs retail (B)**: patch | 1 | 0 | 476 | 0 |
| resource | 10,076 | 316 | 5,823 | 0 |
| stream | 149 | 1 | 55 | 1 |

cp12 is three lua files on top of the Steam data. It equals steam everywhere else.

## Steam to Fix v1.1, in detail

### Gameplay data (patch\CMN, the lua tables)

The game loads `boot/game/const.lua` (the only `const*.lua` name in the exe), from `patch\CMN` before
`resource\CMN`. Its `charas` table gives each character's code, vitality, partner, unlock condition and
costume count. The lineage:

| File | steam | cp12 | fix11 |
|---|---|---|---|
| `patch\CMN\boot\game\const.lua` | e66b1acb 77,366 B (v2013) | 8f33bbb6 84,625 B: the 12 DLC characters `unlock 'dlc_b'` → `'default'`, and 5 new entries: MGM (Mega Man), PCM (Pac-Man), WHC (Toro), CMG (Cole), BLC (Kuro), 3 costumes each, plus 3 BGM entries | 9afa2c71 83,918 B: cp12's file with the "costume fix": the 5 new characters get 1 costume, and new values: Toro and Kuro `vital` 600/1000 → 750, Cole 800 → 850, Kuro becomes `animal`, camera and IK values (kept as `const.lua.bak-pre-costumefix` = cp12's) |
| `patch\CMN\boot\game\const00.lua` | – | e66b1acb (= Steam's const.lua) | 661f831c: Steam's const.lua with the 12 unlocks only |
| `patch\CMN\boot\game\arcade_const.lua` | – | 7d448bdc | 7d448bdc (arcade route character lists) |
| `resource\CMN\boot\game\const.lua` | 0ba64ebf 76,075 B | (Steam's) | 2a3b2af4 76,099 B: the 12 unlocks only (+24 B = 12 × `dlc_b`→`default`) |
| `patch\CMN\ui\pre_battle\chara_select\chara_select_cluster_control.lua` | – | – | ab03ac7b: shader cluster overrides for costume 99 of JIN, BRY, HUG, ZGF, CHR |

The vitality changes make `const.lua` gameplay data: two players with different `const.lua` play different games
with these characters. That is why the netplay fingerprint covers it.

New move data, `patch\CMN\battle\regulation\{latest,v2,v3,v4}\<MGM|PCM|WHC|CMG|BLC>\*.bac|.bcm` and
`*.eff.bac` (30 files): the five characters' actions and commands for each regulation (`latest` = v2013).
**For the 50 characters the Steam version has, every move file (`.bac`, `.bcm`, in `patch` and `resource`)
is byte-identical between steam and fix11**: their gameplay is the same; fix11 only adds.

Other patch changes: `chara_select.emz` and `chara_select_simple.emz` (new select screens with the extra
slots), `selector_layout.emz` (189 → 413 B), `command_list.emz` (9,060 → 63,544 B; the old one kept as
`.compressed`), `*.light.emz` for the 5, `ENG\ui\gem_customize\gem*.m4s` (gem screen text), 4 epilogue
subtitles.

### Content (resource, stream)

| Added in fix11 | Files | MB |
|---|---:|---:|
| Costume 03 (console swap costumes) for every character: `resource\CMN\battle\chara\<C>\<C>_03*` (models, materials, colour clusters) | 571 | 397 |
| The 5 PS3/Vita characters: models, motions, effects, voices (`stream\...\<C>_DLG_*.awb`), BGM, trials, call-outs of every character to them (`RYU_CAL_MGM_E.acb` ...) | 1,615 | 172 |
| UI (select screens, faces, names, icons, battle comments in 12 languages, command lists, `initial_window`) | 180 | 125 |
| Movies (`xpl_11/25`, `xed_11/25` for the new characters; a new opening `xop_01_low.wmv`, the old one kept as `xop_01_low1.wmv` and `xop_01_backup.wmv`) | 8 | 155 |

Of the 2,634 files fix11 adds or changes in the three trees, 92 (156 MB) already exist byte for byte elsewhere
in the Steam install (e.g. an epilogue subtitle shared between characters, costume materials reused), 168
(204 MB) are changed versions of a Steam file at the same path, and 2,374 (849 MB) are content Steam does not
have at all.

Only in Steam: `resource\CMN\battle\chara\RYU\RYU.obj - Kopia.ema` (a stray copy on this PC, "Kopia" =
Polish "copy"), `resource\<lang>\ui\store\steam_store.m4s` ×11 (the Steam store screen), `stream\...\xop_01.wmv`.

### DLC

SFxT's DLC (12 characters, swap costumes, gem packs, colours) is on disc; ownership unlocks it. The two exes
differ here:

- Steam exe: `XG::SFTK::DLC::LoaderSteam` and `Store::ContentsManager(Simple)Steam` (classes only the Steam
  exe has): ownership from Steam.
- GFWL exe (cp12, fix11): `DLC::LoaderXenon`. It mounts content packages through XLive (`XContent*`) and reads
  `<pack>\Content\dlc_dat_*.cfg` (a license table) and `dlc_*.emz`. In fix11, XLLN serves
  `XLiveLessNess\dlc\43430FA5\Pack_000-099 ... Pack_900-999`: ten packs whose `dlc_dat_990..999.cfg` grant
  `license = {1, n}` for every index (all DLC). The packs hold only these licences, a `content.xbx` (XLAST
  metadata) and an icon; the DLC content itself is in `resource\`.

So the community's "all DLC and costumes unlocked" is part data (`const.lua` unlock flags) and part runtime
(the licence packs XLLN mounts). Without XLLN (Ember's pure mode), the Community exe needs Ember's xlive to
answer the content enumeration the same way, and the Steam exe answers from Steam ownership. That is code,
not data: see EMBER_PATCH.md, "DLC licences".

## Retail 1.0 (comparison)

The 2012 retail exe with no `patch\` data at all (one `mission.clg`), so no v2013 regulation. It has 3,397
fewer resource files than Steam (2,731 of them `battle\chara`: the 12 DLC characters' files and later
costumes) and an older one-pad `default_input.ini`. It is the game before v2013: different gameplay, and the
sidecar does not support its exe. The XLLN quick patch knows it (multi-instance offset 0x1644E9 for
`cfd1fe88`).

## Exe code: is the gameplay the same?

`scripts/patch/compare_code.py` pairs every virtual function of the Steam exe (Steamless output `662b50cd`)
and the GFWL 1.4 exe (`13d70093`) by RTTI class and vftable slot, cuts each at its padding, masks relocated
dwords and rel32 branch targets, and compares the bytes (opcodes, registers, field offsets, immediates such as
frame counts and damage constants). Result:

| Namespace | Identical | Same code at another address | Different |
|---|---:|---:|---:|
| `XG::SFTK::Battle` (all battle code: characters, actions, input, time, projectiles, HUD) | 2,269 | 1 | **0** |
| `XG::SFTK::NetworkMode` | 2,150 | 0 | 0 |
| everything else | 4,557 | 0 | 19 |
| **Total (8,996 paired)** | 8,976 | 1 | 19 |

The 19 different ones are in `Store` (8, the Steam store vs the Marketplace), `MainMenu` (6), `NetSys` (1), a
global (1) and the C++ runtime (3). Classes only in the Steam exe: `DLC::LoaderSteam`,
`Store::ContentsManagerSteam`, `Store::ContentsManagerSimpleSteam`, Steam `CCallback`s. The two exes are one
2013-04-05 source tree linked twice, 58 minutes apart, for two platforms. **The battle code is the same.** This
matches the sidecar's experience: both builds have one memento table layout (54 mementoable classes, same
subobject offsets) and the same hooks at ported addresses (`src/sfxt/System.cxx`).

Limits: non-virtual functions are compared only through the virtual ones that call them (call targets are
masked, so a changed non-virtual callee would not show); data in `.rdata` (float tables) was not compared.
The netplay desync check (`net: final frame` checksums between a Steam and a Community player) is the
runtime test of the rest. Since beta 13 the sidecar itself makes the two sims differ: the voice lines run in the
sim (voice stubs end on their cue length, the voice chain and every human's lines) only on a build whose online
row (`OnlineBuild.cxx`) has the voice columns, which only Community has so far. The room fingerprint names that
(`;sim=voices` / `;sim=stock`), and Steam / Community cross-play is refused until Steam has the columns.

`fc1d9604` vs `13d70093`: two bytes, the XLLN quick patch (`XLiveLessNess\xlln-quick-patch\
xlln-street-fighter-x-tekken.json`): file offset 0x16BA59 `75`→`EB` (allow several instances) and 0x42249D
`74`→`EB` (spectators restart their input frame numbers at each round, as players do). Neither touches
offline or Ember gameplay. XLLN applies them in memory; the fix11 folder has them in the file.

### In-memory patches (sidecar), listed apart

The Ember SFxT Patch needs no exe change. The sidecar already patches the running game in memory for netplay
(battle step, pad input, save/restore, sound during resimulation, HUD, title waits; `src/sfxt/Sidecar.cxx`).
Candidates if wanted, all in memory, per build: the multi-instance byte (local two-instance tests on the Steam
exe), and the DLC licence answers (see EMBER_PATCH.md). The spectator byte concerns GFWL spectating only.

## Steam Deck

Not inventoried: the Deck was unreachable for the whole session (SSH: no route to host; no ARP reply).
To add it: `python3 sfxt_patch.py detect --game ~/Games/sfxt-community-bin --json` there (read-only), or a
full inventory with `find ~/Games/sfxt-community-bin -type f -exec sha256sum {} +` compared with
`fix11.csv`.
