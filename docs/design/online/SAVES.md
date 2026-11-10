# SFxT native online: save location, instance isolation, benchmark rank (RX3)

Status: **partial** (2026-11-08). The save root, the folder naming, the write pattern and the
computer-rank storage are settled with evidence lines. The isolation recipe is verified by hand on
one instance. Two parts are not verified by hand:

- **The benchmark dialog itself.** Online Battle cannot be reached without Ember xlive. The rank
  gate is checked by code reading and by the value in memory, not by seeing the dialog stay away.
- **Two live instances on one save.** The task allowed one instance, so the answer in §4 is
  inferred from the traced file calls.

Addresses are Community Fix v1.1 `SFTK.exe` (sha fc1d9604…), image base 0x400000, unless marked S:
(Steam 662b50cd). Raw logs and shots are in `D:\sfxt-re\tmp\e2e-runs\20261108-rx3-saves\` (run table
in §7). The tools are in `D:\sfxt-re\tmp\rx3\tools\`, outside the repo.

## 1. Answers

| Question | Answer |
|---|---|
| Save root (U5) | `SHGetFolderPathA(CSIDL_PERSONAL)` + `CAPCOM\SFTK\savedata\<xuid as %016I64x>\`. The game builds it itself; xlive is not involved (§2). |
| What xlive decides | Only the XUID in the folder name. The game first asks `XUserGetSigninInfo(user, 1 = ONLINE_XUID_ONLY)`, and falls back to flag 2 (offline) when that is 0. Under the compat stub the online XUID is 0, so every save today is `1000100010001000`. |
| `XLiveContentGetPath` (5355) | Not on the save path. The compat stub answers an empty string with length 0 (`ret 0x10`), and the game never opens a content path for saves. `SXT_SaveData` is a separate string, not part of the folder name (§2). |
| Files | `save.dat` (657,429 B), `LIST` (197,071 B), and `0`..`599` (600 × 24,008 B, created with the save). |
| Write pattern | `save.dat` is rewritten in place: `CreateFile(GENERIC_WRITE, share 0, CREATE_ALWAYS)`, the whole 657,429 B, flush, close, all within about 2 ms. No temp file and no rename. Reads use `share FILE_SHARE_READ`, read the whole file and close at once. No handle stays open. |
| Two instances, same XUID | No byte-level corruption is expected. The result is **lost updates**: each instance rewrites the whole file from its own memory, so the last writer wins. There is also a small window in which a boot-time read meets an exclusive write. Not run with two instances (§4). |
| Config | `config.ini` and `input.ini` sit in `<Documents>\CAPCOM\SFTK\` and come from the same CSIDL_PERSONAL root, so a redirect isolates them too (§3). |
| Rank encoding (U4) | u32 at C `0x11C1614`. **0 = not benchmarked** (Online Battle shows `ID_DLG_WARNBENCH2`). 1..5 = A..E, **1 = best**. The lobby filters treat 0 as 5 (S `0x427B90`, S `0xA8E530`: `if (!rank) rank = 5`, and rank `n` allows connection filters up to `5 - n`). |
| Rank storage | Inside `save.dat`, in the option data's ScreenSettings record: **rank at file offset 0x11423, settings hash at 0x11427** (this save version). Both are u32. The file has a checksum at offset 4, so do not patch `save.dat` by hand. |
| Rank hash rule | On load (C `0x7ED450`, compare at C `0x7ED52C`), `if (savedHash && savedHash != currentHash) rank = 0`. `currentHash` (C `0x11C1610`) is a hash of the display settings. So **a saved rank only survives when `config.ini`'s display settings equal those at the time it was saved** (run 9b). |
| Safe pre-seed | Write `1` to C `0x11C1614` **after the save has loaded**, at the main menu. That is SC1's `SFXT_BENCH_RANK`. The value stays in memory until the next load, and the game stores it, with the current hash, at its next save (run 7: written at 47.6 s, saved at 50.6 s; run 8: back after a restart). |

## 1a. The save envelope and protected data (COMPAT, 2026-11-10)

Every file of a save folder (`save.dat`, `LIST`, and the 600 slot files `0`..`599`) is one envelope (Hex-Rays on
`fix11.i64`, Community fc1d9604):

```
[u32 size][size bytes of data][4 bytes: the data's CRC-32, through XLiveProtectData]
```

- **Write** (C 0x5CBDE0, from C 0x5CAD90): `XLiveCreateProtectedDataContext({8, 0})`; the CRC (C 0x768FA0, the zlib
  CRC-32); `XLiveProtectData(&crc, 4, NULL, &cb)` for the size (its result ignored); the envelope; `XLiveProtectData`
  into its tail; `XLiveCloseProtectedDataContext`. A size of 0 is never written.
- **Read** (C 0x5CBEE0, from C 0x5CB910): the protected size must come back **4**, the 4 bytes must equal the CRC, and the
  file is refused when `XLiveQueryProtectedDataInformation` reports flag 1 while `XUserGetSigninInfo(user, 1)` gives a
  nonzero XUID.
- The compat stub, XLiveLessNess and Ember's xlive.dll all protect **by copying** (the stub and XLLN disassembled; Ember
  `ApiProfile.cxx`), and Ember answers flags 0 (its online XUID is nonzero, so flag 1 would refuse every save). So a save
  any of the three wrote loads under the others, byte for byte. The e2e seed (`past-unlock`, 602 files): `save.dat` is
  657,429 B = 657,421 of data + 8, its tail `78 2b 71 09` is the CRC 0x09712B78 of the data; `LIST` likewise.
- `SfxtXliveSaves` runs both routines on Ember's ordinals call for call: made-up envelopes, and (on DEV) a copy of the
  seed, every file loading and written back identical. A save made by real GFWL (its protected tail longer than 4) is
  refused by the stub, XLLN and Ember alike.

## 1b. The save folder across xlive.dlls (COMPAT, 2026-11-10)

The folder is the XUID the game asks for (§1), in `%016I64x`. With the sidecar's patch (`0x7F92F9`, flag 2) that is the
offline XUID:

| xlive.dll | Offline XUID (flag 2) | Online XUID (flag 1) | Folder with the patch | Folder without it |
|---|---|---|---|---|
| The compat stub | `0x1000100010001000` | 0 | `1000100010001000` | `1000100010001000` (the fallback) |
| Ember's (COMPAT and before) | `0x1000100010001000` | `0x0009xxxxxxxxxxxx` (I1) | `1000100010001000` | `0009xxxxxxxxxxxx` |
| XLiveLessNess (`xlive.dll.xlln-original`, 5267) | `0xE0000000` + its low dword | `0x00090000` + the same low dword | `e0000000xxxxxxxx` (Beta 1 on a player's PC) | `00090000xxxxxxxx` (a Community Fix without Ember) |

Beta 1's launcher gave every player XLiveLessNess (D23), so their progress is in an `e0000000…` or `00090000…` folder,
which Ember's xlive does not read. The launcher (with Ember's xlive, in the Documents the game will use: the player's, or the
instance's with `SFXT_DOCUMENTS=instance`) copies the newest
such folder's files into `1000100010001000` when that has no `save.dat` (FirstStart.hxx `CarryOverSource`,
`CarryOverSave`; the original stays; an existing save is never replaced) and logs `save: the save in savedata\<folder>
copied to savedata\1000100010001000 ...`. The envelope is the same (§1a); that nothing inside `save.dat` ties it to its
folder's XUID is not verified yet (the test PC boot with a carried-over XLLN save checks it).

## 2. Evidence: the path

Static (Community; capstone on the same bytes, cross-checked against the Steam Hex-Rays output from RX2's
`rank-steam*.txt`):

```
0x56C51A  "CAPCOM\SFTK\" with "$Windows/SaveGamePath"     root of the save path
0xAF13BF  "CAPCOM\SFTK\config.ini" with "$Windows/ProfilePath"
0x5CA5EB  call [SHGetFolderPathA]  push 0,0,5,0      ; CSIDL_PERSONAL = 5
0x5CAB2A  call [SHCreateDirectoryExA]                 ; creates ...\savedata\ on demand
0x7FC3B3  push "savedata"; call 0x5CA580; call 0x7F9260
0x7F92F8  push 1   ; XUserGetSigninInfo(user, ONLINE_XUID_ONLY) via vtbl [0x11C9720]+0x30
0x7F9312  jne      ; XUID != 0 -> use it
0x7F9326  push 2   ; else XUserGetSigninInfo(user, OFFLINE_XUID_ONLY)
0x7F933F  push 0xE3BF64 "%016I64x"                    ; folder name = XUID, lower-case hex
```

The byte at `0x7F92F9` is the `01` of `push 1`, the byte SC1 patches to `02` (`saveXuidPush`).
`0xE3BF54 "SXT_SaveData"` is a separate string, and `"%016I64x"` follows it at `0xE3BF64`.

At runtime (rx3.js hooks the game's own imports; the Documents folder is redirected to the instance):

```
run 2  [   3599] rx3: SHGetFolderPathA csidl 0x5 -> 0x0 "C:\Users\FRaccie\Documents" redirected to "D:\sfxt-re\tmp\rx3\inst1\docs"
run 2  [  38814] rx3: GetFileAttributesA "...\inst1\docs\CAPCOM\SFTK\savedata\1000100010001000\save.dat" = 0x20
run 2  [  38848] rx3: SHCreateDirectoryExA "...\inst1\docs\CAPCOM\SFTK\savedata\" = 183
run 2  [  39063] rx3: CreateFileW "...\savedata\1000100010001000\LIST" access 0x80000000 share 0x1 disp 3 ... read 197071
run 2  [  39081] rx3: CreateFileW "...\savedata\1000100010001000\save.dat" access 0x80000000 share 0x1 disp 3 ... read 657429
run 6  [  32726] rx3: XUserGetSigninInfo(ONLINE_XUID_ONLY) answered 00090000E2E00001
run 6  [  32773] rx3: GetFileAttributesA "...\savedata\00090000e2e00001\save.dat" = 0xffffffff
run 7  [  50591] rx3: CreateFileW "...\savedata\1000100010001000\save.dat" access 0x40000000 share 0x0 disp 2 ...
run 7  [  50593] rx3: CloseHandle "...\savedata\1000100010001000\save.dat" wrote 657429 read 0
```

Run 6 then created `savedata\00090000e2e00001\` (save.dat, LIST, 0..599) at 14:28:29. That confirms
XLIVE_API §1.2: an online XUID moves the player to a new, empty save unless `0x7F92F9` is patched.

With an empty redirected root (run 1), the first Start showed "Cannot find saved data. Would you like
to create new save data?" (`run1-fresh\shots\r1-02.png`). The game started fullscreen at the desktop
size, because the redirected root had no `config.ini`. That shows `config.ini` is read from the same
root.

The owner's real `C:\Users\FRaccie\Documents\CAPCOM\SFTK` was hashed before and after every RX3 run,
and it is unchanged (`documents-before.sha256` = `documents-after.sha256`, 1,808 files). Its
`savedata` holds two folders made by RX1's XLLN runs at 13:44: `000900006b809b4c` and
`00090000f289caf6`. Those are XLLN's per-instance XUIDs, written into the real Documents because RX1
did not redirect. RX3 left them alone, and the owner may delete them.

## 3. Recipe for the e2e harness (E2H `-SaveRecipe`, M1)

Goal: N instances with isolated saves and config, none touching the player's Documents, and no
benchmark dialog.

**Recipe A (recommended; needs one plan addition, see §6).** Each instance gets its own Documents
root:

1. The sidecar hooks the game's `SHGetFolderPathA`/`SHGetFolderPathW` imports. For
   `(csidl & 0xFF) == CSIDL_PERSONAL (5)` and a successful call, it replaces the path with
   `<SFXT_DATA_DIR>\documents`, creating the folder if needed. Nothing else is touched (CSIDL 0x24
   and 0x8023 are also asked for and pass through). This is exactly what `rx3.js` did in runs 1-9b.
2. Before launch, E2H gives each instance's `<SFXT_DATA_DIR>\documents\CAPCOM\SFTK\`:
   - `config.ini`: a fixed e2e copy (windowed 1280x720, so shots and window placement are
     predictable);
   - `input.ini`;
   - `savedata\<folder>\`: a **seed save made once by a test instance** that went through the first
     start (Start → "Cannot find saved data" → Yes, then the notices with OK). Never a player's
     save (BUILD_PLAN FIRST-START). `<folder>` is `1000100010001000` while `0x7F92F9` is patched
     (the default). With `SFXT_SAVE_XUID=online` it is the instance's XUID in `%016I64x`
     (`00090000e2e0000<n>` for `SFXT_INSTANCE=n`, I1).
3. The sidecar sets the rank: `SFXT_BENCH_RANK=1` writes 1 to `0x11C1614` once at the main menu
   (SC1). Seeding a rank inside the save also works, but only while `config.ini`'s display settings
   equal those it was saved with (run 9b reset it to 0). The memory write does not depend on that.
4. The same XUID in every instance is then safe: each instance has its own file. `SFXT_SAVE_XUID`
   can stay `offline`.

**Recipe B (works with the frozen I11 as it is, weaker isolation).** `SFXT_SAVE_XUID=online` with
`SFXT_INSTANCE=n` puts each instance in `Documents\CAPCOM\SFTK\savedata\00090000e2e0000<n>\`.
Seed those folders as in step 2, and set the rank as in step 3. The costs:

- the test folders land in the player's real Documents;
- `config.ini`/`input.ini` are shared by every instance and by the player's own game;
- it depends on Ember xlive reporting the I1 XUID.

Use it only until Recipe A is in.

**Verified by hand (one instance, offline XUID, Recipe A done by `rx3.js` instead of the sidecar):**

- runs 2, 3, 7, 8 and 9b used only the redirected root;
- run 7: the rank was written in memory, then saved by the game;
- run 8: after a restart, the rank came back from the save (`rx3: rank 1 hash 0x10527c0` at 32.7 s,
  right after the `save.dat` read);
- run 9b: with a different `Resolution=` the rank came back as 0, as the hash rule says.

## 4. Two instances on one save (U5), inferred

From runs 2, 7 and 9b, the game opens `save.dat` only for whole-file reads at load (share READ) and
whole-file in-place writes (share none, CREATE_ALWAYS). With two instances on the same folder:

- Each instance holds the whole save in memory and rewrites it whole, so one instance's progress
  overwrites the other's (lost update). The file stays consistent.
- An exclusive write blocks a concurrent open for about 2 ms. An instance that loads in that window
  fails to open the file, and may then show "Cannot find saved data" or a load error. E2e instances
  that all start together at the title make this plausible.
- `LIST` and the 600 slot files are written at creation. Run 7 did not rewrite them on an options
  save. Nothing here shows that they are shared safely.

So the plan's default holds: give instances separate saves (Recipe A, or B). A two-instance run that
confirms the lost-update behaviour is left for M1. It costs nothing there, because M1 starts two
instances anyway.

## 5. Findings outside the save question (for RX1, E2H, XD)

- **RX1's "dead main menu" is a tracer artefact, not an XLLN or sign-in problem.** With Frida
  `Interceptor.attach` hooks on the pad update (`0x7A5F80`), the flow row (`0xBD2900`) and the
  integrity check (`0x8BDBA0`), the menus and dialogs took **no input, real keyboard included**:
  - runs 1-2: xtrace.js, the save dialog and the main menu dead;
  - run 5: only those three game hooks, the main menu dead to real Down keys.

  Without those hooks, the real keyboard drove the title, the main menu, Arcade, the Options menu
  and dialogs (runs 3, 7). Pad-entry injection (the press file) did not move menus in any hooked
  run. RX1's rerun should drop the game-function hooks (keep the import-table hooks, which ran in
  runs 3-9b without harm), or verify that the sidecar's Detours `SFXT_PRESS` moves menus before E2H
  relies on it for the first start.
- **Signed in to LIVE on the compat stub, the game dies at the title** (runs 4, 4b, about 32.5 s).
  This is the stack-cleanup bug in XLIVE_API §1.6. With 62/34/5309/5377/5346/5266 replaced by
  correct stdcall stubs (in the game's import slots, because the compat stub shares one body between
  many ordinals), it got past that point (run 6). Ember xlive must replace these six, as the plan
  says. Do not test LIVE sign-in on the bare compat stub.
- **First start under LIVE sign-in** adds a dialog: "Your downloadable content could not be loaded
  properly. It may not be implemented correctly in the game." with OK (run 6,
  `after-title.png`). It came from the content enumeration answered by the compat stub. Add it to
  the FIRST-START notice list for the guide and E2H.
- Under the compat stub (sign-in state 1), LIVE Battle shows "You are not signed in to Games for
  Windows - LIVE." (run 3, `r3-04.png`).

## 6. Deviations and plan changes asked for

- **Procmon was not used** (it is not installed, and the shell this run had refuses PowerShell). Frida
  hooks on the game's own file and shell imports gave the same information, with the calling thread
  and the share and disposition flags (`rx3.js`).
- **Instances: one at a time**, as the task said. §4 is inferred, not measured.
- **The benchmark dialog was not observed** (Online Battle needs Ember xlive, package XD). The gate
  is taken from code (ONLINE_FLOW §2.2: C `0xAD2010` reads `0x11C1614`) and from the value in memory.
  M1 must check it: one instance with `SFXT_BENCH_RANK=1` gets past the Online Battle item, and one
  without it shows `ID_DLG_WARNBENCH2`.
- **Plan addition requested (I11 and I10, owned by S0/SC1):**
  - a variable such as `SFXT_DOCUMENTS=instance` that turns on the CSIDL_PERSONAL redirect to
    `<SFXT_DATA_DIR>\documents` (Recipe A);
  - a DllMain log line `sidecar: documents <path>|player`.

  Until the plan takes it, E2H uses Recipe B.
  - **Done (UNLOCK, 2026-11-09):** `SFXT_DOCUMENTS=instance` and the line `sidecar: documents <path>|player` (I10,
    I11); the harness uses Recipe A with a seed made by a test instance's first start (NOTICES.md §5).
- `D:\sfxt-re\tmp\e2e-runs\20261108-rx3-saves\golden-rank1\` was made from a copy of the owner's
  own save. It is evidence for runs 7-9b only, and **must not be used as an e2e seed**.

## 7. Runs

Build: Community Fix v1.1 `SFTK.exe` fc1d9604. The instance is `D:\sfxt-re\tmp\rx3\inst1` (asset
folders are junctions to the reference install; `xlive.dll` = `sfxt_xlive_compat.dll` b332a5bd; no
sidecar, no XLLN). One PC, no impairment, Frida 17.26.2.

| Run | Hooks / identity | Result | Deciding lines |
|---|---|---|---|
| 1 `run1-fresh` | xtrace + rx3, empty root | "Cannot find saved data" shown; dialog dead to input (tracer) | `GetFileAttributesA "...\1000100010001000\save.dat" = 0xffffffff` |
| 2 `run2-seeded` | xtrace + rx3, seeded root | save loaded from the redirected root; main menu dead to input | `CreateFileW "...\save.dat" ... read 657429` |
| 3 `run3-noxtrace` | rx3 only | menus work with the real keyboard; LIVE Battle → "not signed in" | shots `after-title.png`, `r3-04.png` |
| 4, 4b | rx3, sign-in 2, XUID E2E00001 | game ended at the title (compat cleanup bug); 4b is the one retry | `XUserCheckPrivilege 252` then `DETACHED process-terminated` |
| 5 `run5-padhook-control` | rx3 + pad/flow/integrity hooks | main menu dead to injected and real Down | `press: queue 0x2`, shots `r5-02`, `r5-03` unchanged |
| 6 `run6-online-xuid-fixed` | rx3, sign-in 2, cleanup fixed | save folder follows the online XUID; DLC notice; save created; game ended 9 s later | `...\savedata\00090000e2e00001\save.dat` |
| 7 `run7-rank-seed` | rx3, seeded root | rank written in memory, then saved with the hash | `wrote rank 1`, `save.dat access 0x40000000 share 0x0 disp 2`, `wrote 657429` |
| 8 `run8-rank-reload` | rx3 | rank restored at load | `rx3: rank 1 hash 0x10527c0` after the read |
| 9, 9b | rx3, `Resolution=1280x720` | 9: infra (Enter missed the title, retried once); 9b: rank reset to 0 by the hash mismatch | `rank 0 hash 0x11024c0`, no `rank 1` after the read |

Desktop note: another session's `SSFIV.exe` ran on this desktop throughout RX3 and held the foreground
at times. Run 9's missed Enter is attributed to that.
