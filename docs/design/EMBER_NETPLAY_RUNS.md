# SFxT Ember netplay: the integration's running log

The branch `ember/integration` (worktree `D:\sf4-wt\sfxt-int`) puts the four lines of work together (the shell's match
flow, the picker, the port base, the rollback core) and connects a room's match to the rollback core (package A3 of
EMBER_ROLLBACK_CORE.md section 8). Every run is on the Linux laptop: the tree `/mnt/games/sfxt-build-flow` (sources
`sfxt`, library `lib`, build `build`, helper `helper`), scripts in `~/sf4/scratch/sfxt/int` (`int-sync.sh`,
`int-build.sh`), the two-copy rig `~/sf4/scratch/sfxt/m3` (game copies `game-a`, `game-b`, prefixes, data folders,
`shots/`). Newest entries last.

## 2026-12-03, Part 1: the merges and the library's tip

Commits: `6e39b40b` (picker-ui), `67d67539` (port), `bee638c2` (game), `29cd6404` (library tip).

- **Build** (clang-cl cross build, SFXT_LAB=ON, `int-build.sh` with `INT_HELPER=1`): DLL, launcher, patch tool, xlive,
  helper (`scripts/build-helper.ps1`, from the library at 1d17af99e). Tests: 89, 88 passed, 1 skipped
  (`SfxtXliveCompatDiff`, skipped by design off Windows), 0 failed.
- **Addresses** (`tools/check_addresses.py`): Steam 168 checked, 168 passed, 11 absent; Community 178 checked, 178 passed.
- **Smoke, two copies** (rig m3, Community v1.2 under Proton): both boot to the main menu with the shell; a private room
  by copied invitation (the room page's buttons moved: Invite is at 385,804 and its menu's Copy invitation at 471,858 of
  the 1600x900 window); the picker opens from the seat's fighter button (board, team pane: Rolento & Guile). The
  developer local match (`SFXT_LOCAL_MATCH=1 SFXT_BOT=1`, 1 round of 30 s) ran once: both copies "P2 wins", rounds 0-1,
  the room heard `match ended table=0 generation=1 result=1`, both back at the main menu.
- **Smoke, the lab switch** (`SFXT_SYNCTEST=1`, developer launch Ryu/Guile v Ken/Dhalsim): `battles driven by the
  rollback core's lab`, `22 hooks verified and committed`, `lab: battle 1 bound`. Then, at the first fight frame (888),
  the first restore: `MISMATCH (the game failed) ... the scene request is a heap string, which a restore cannot put back`
  (FlowState::PutRequest: the Battle Flow machine's request string at +0x74 has a heap buffer by then). The lab's runs so
  far were reference runs (depth 0, no restore), so this is the first restore of a launched battle seen anywhere.
- The lab found and fixed the same request layout in parallel (`b46e9f3b`: MSVC 2010's string, text +0, size +0x10,
  capacity +0x14); merged in `a15e5582`. The synctest then got past the first restore (frame 888) to the next finding
  (projectile vector padding, also the lab's, `379fc8ea`).

## 2026-12-03, Part 2: package A3 (`21b04c14`)

`battle/NetplayBattle`, `battle/BattleStack`, `game/FrameLimiter`, `ember/RoomBattle`, `ember/SfxtVerification`,
`lab/NetplayBot`; SfxtBattle, LocalMatch and `SFXT_LOCAL_MATCH` deleted. Build: 93 tests, 92 passed, 1 skipped
(`SfxtXliveCompatDiff`). New tests: `SfxtNetplayBattle` (phases), `SfxtNetplayBattle_match` (a whole match on two
machines at delay 2 over the impaired link: the same result from the same confirmed frame, every checkpoint equal),
`SfxtNetplayBattle_failure` (a state failure latches, the battle leaves alone), `SfxtGameFrameLimiter`.

## 2026-12-03, Part 3: rung R3 through a private room (build `a15e5582`)

Rig: `~/sf4/scratch/sfxt/int/int-r3.sh` on m3 (`room <delay>`, `match <n>`, `keep <name>`); each copy's side played by
LabBot (`SFXT_NETPLAY_BOT=mix,11` on A, `mix,22` on B); the seat delay fixed in each copy's settings (auto off); a
private room of 1 round of 30 s by copied invitation; picks from the picker (A Rolento & Guile, B Ryu & Ken); stage
from the room (Jurassic, JUR/0). Logs `~/sf4/scratch/sfxt/int/runs/r3-*-{a,b}.log`.

**The way from the room to the session works end to end.** Both copies: `armed`, `battle System ...: netplay`, the
room heard the load, the session started on the runtime's endpoints (`session: started as P1, port 35010 ->
127.0.0.1:40425, delay 2`; P2 likewise), synchronized, ran; the result taken on a confirmed frame on both, the same
frame and winner; back at the main menu the room heard the end and the table showed the score (`1 - 0`, "player1 won
a game at table 1"); `Ready for rematch` started the next match from the room on both.

| Run | Delay | Result (both copies) | First fight frame (X4) | Rollbacks A / B (deepest) | Held A / B | Pacing A / B (ms, process totals) |
|---|---|---|---|---|---|---|
| r3-d2-m1b | 2 | frame 3028, side 1, 1-0 | 1228 / 1228 | 0 / 0 | 0 / 23 | sped up 61.6 / slowed 46.3 |
| r3-d2-m2 (rematch) | 2 | frame 3028, side 2, 0-1 | 1228 / 1228 | 0 / 0 | 0 / 20 | sped up 132.7 / slowed 87.2 |
| r3-d0-m1 | 0 | frame 3028, side 1, 1-0 | 1228 / 1228 | 270 (6) / 78 (6) | 0 / 28 | slowed 240.1, sped up 120.4 / slowed 57.7, sped up 198.3 |
| r3-d0-m2 (rematch) | 0 | frame 3028, side 1, 1-0 | 1228 / 1228 | 0 / 435 (1) | 0 / 21 | sped up +63.4 / slowed +48.9 |

- **Checkpoints: every compared checkpoint differs**, from the first (frame 30, in the intro): 146 + 140 at delay 2,
  147 + 146 at delay 0. Attributed (a diagnostic build that kept each part's Peers-scope hash and bytes at frames 0 and
  30, `runs/r3-d2-diag4-bytes-{a,b}.txt`): at frame 30 only **E2 fighter tail #0..#3** and **E3 motion #0..#3** differ.
  E3 motion holds heap pointers (A `8011b413`, `e00fb413`, `70609613` against B `f0762e0f`, `50752e0f`, `10c9a413` at
  +0x808..+0x8b4) and bytes no one wrote (+0x8d4: `6f70466c 61677300` = "opFlags", `55555555` against floats); E2
  fighter tail #1 +0x1a74 "MN_M" against 1.0f, #1/#2 +0x1aec 2 and 0 on A, 0 and 2 on B, #2 +0x18 a pointer on B only.
  At frame 0 Chara::Detail::Actor #0..#3 also differ (+0x1d24, garbage floats), equal again by frame 30. Not a start
  difference: the Settings are byte-equal outside 24 pointer words, the seed and the first fight frame are the same,
  and the results agree. These are hash-mask gaps in the Peers scope of the E2 and E3 gap regions (the lab's).
- **X4 answered: yes.** Both copies reach the first fight frame on the same GGPO frame (1228) in every match: no start
  gate needed.
- **Rollbacks at delay 0 are lopsided**: 270:78, then 0:435 (deepest 1). The rift stays between 0.5 and 1 frame, inside
  the pacer's dead zone (0.75 frames), so the copy ahead predicts the other's latest input every frame and rolls back one
  frame at each change. Pacing applies both signs across the copies (one shortens, the other lengthens) and on one copy
  both in the first delay-0 match. X10 (the gain) and the dead zone need R5's runs; not tuned here.
- **Slowest step 135..269 ms** in the 15 s windows that had rollbacks at delay 0 (4..17 ms in windows without): a
  rollback frame costs far more than the lab's medians suggest. For the lab.
- **The other machine gone mid-fight** (r3-d0-kill, `kill -9` of B 40 s into match 3): A warned ("Connection unstable"),
  failed 6.5 + 1.5 s later ("the other machine stopped answering"), left the battle, the notice "Opponent disconnected",
  `the match ends: failed`, the room heard the end.
- The desync check works: at the first differing checkpoint both copies logged `desync: checkpoint 30 ...`, showed the
  notice and left (the runs above used an uncommitted diagnostic patch that logs the desync and plays on, to measure
  everything after it).

## 2026-12-03, Part 4: the second integration engineer's merges, the input-free rig, the first equal checkpoints

Merges: `75915991` (`ember/game` at `a92cb53d`: the determinism fixes, serial job lists in simulated updates, the
match-start listener, the frame record and `refdiff.py`; one conflict in `src/sfxt/Sidecar.cxx`, the lab's install
call: both sides kept, the launched battle and `guests::ResetCaches`), `ffd4b2e2` (`ember/team-seat` at `d9b2aa04`: one
conflict in `docs/design/EMBER_SHELL.md`, the seam table: the team lineup row from team-seat, the Battle and BuildId rows
from integration; the stale "verifier with nothing to compare" row now names `SfxtVerification.cxx`). Library
`sfxt/lib` at `96729ee0c`.

- **One composition of the core's hooks** (`85102f88`): `BattleStack::Install(log, matchStarted, why)` passes the
  port base's match-start listener to `BattlePatches`, so a room match resets the guests' caches (until now only the
  sidecar's old `MatchSeedHook` did, and it is not attached when the core owns battles); `lab/SyncTestLab` builds on
  `BattleStack` instead of its own copy of the composition.
- **Build** (`b086fdfe`): 96 tests, 95 passed, 1 skipped (`SfxtXliveCompatDiff`, by design off Windows). The first build
  failed `SfxtPatchCore` under Proton only (passes on Windows and in a fresh prefix): Wine hands out small process ids
  again and the test's `sfxt-patch-test-<pid>` folders were left by an earlier run; the test now empties them.
- **Addresses** (`check_addresses.py`): Steam 169 checked, 169 passed, 11 absent; Community 179 checked, 179 passed.
- **The input-free two-copy rig** (`74ef9a95`, `SFXT_DEV_ROOM`, docs/guides/DEV_SWITCHES.md): the copies open, join,
  sit and Ready by themselves through the runtime's commands (the library room self-test's recipe), the invitation
  travels in a file. `~/sf4/scratch/sfxt/int/int-pair.sh run <name> <delay> <matches> [VAR=...]` on the rig
  `~/sf4/scratch/sfxt/int/rig` (own game copies: the m3 rig's were removed by someone on 12-03 ~17:40). No display
  lock, no pad, no clipboard: runs go beside other engineers' runs.
- **The hitch line names its parts** (`FrameTimes`): GameBattle's steps, the session's Step and poll, the frame's whole
  work, and the GGPO calls from the library's rollback diagnostics.

### R3 run r3b-d2-s1 (delay 2, build `74ef9a95`, `SFXT_LAB_FRAMES=1`)

Picks from each copy's picker (A Rolento & Guile, B Ryu & Ken), Jurassic, 1 round of 30 s, LabBot mix 11/22.

- **Checkpoints: 64 compared, 63 equal**, from frame 30 to 1890 (the first equal confirmed checkpoints between two
  copies). First mismatch: confirmed frame 1920; both copies showed the desync notice and left.
- Attribution (refdiff.py over both copies' frame records): every Peers part equal at 1904-1921 except **`E8_voice`**,
  from state frame 1909 (A `4/0/d4dc3b3079448b95`, B `4/0/89ced6efdb7f3d3b`; equal at 1908); stream, clock, ignored
  flag and fed pads equal. The match's only rollbacks were around 1724-1743 (A 11, deepest 2; B 7). This is the lab's
  open E8 voice finding (EMBER_ROLLBACK_INGAME.md, n1-elv-h: the voice component differs after a replay), seen in real
  netplay: handed to the lab. Also still: a frame-0 Peers difference in `Chara::Detail::Actor` (equal by frame 30).
- Pacing at delay 2: A sped up 66.5 ms and slowed 10.3 ms, B slowed 40.1 ms and sped up 3.2 ms; rift EMA +0.00 at
  the end on both; ping through the helpers 15-38 ms.
- Hitches at delay 2 (A 22, B 31 in 1,950 frames): the parts the core times (update 1.5-5 ms, save 0.2, hash 0.2-3)
  are small; the step's and the poll's rest (GGPO's calls) and "outside the battle" (render, shell) are 3-30 ms: see
  the slow-step section.

## 2026-12-03 evening, Part 5: R3 passes, the switch-over, the widened sets

Merges: `ea6201cf` (`ember/determinism-2`: the attack holder's flags word set after its constructor, which was the
frame-0 Peers difference; E9's seed table), `560422bf` (`ember/game` `aa13fbab`: the stage actor is presentation,
which was the E8 voice mismatch; E6 widened; the coverage audit), `131f19bd`, `c705cfd7` (`ember/game` later tips).
`check_addresses.py` on `c705cfd7`: Steam 178 checked, 178 passed, 11 absent; Community 188 of 188. Builds: 97 tests on
`560422bf` (96 passed, 1 skipped), 87 after the switch-over (86 passed, 1 skipped; the ten fewer are the old netcode's
own tests). Under load a single test sometimes times out (`SfxtMultiInstancePatch`, `SfxtFastBoot`); each passes
alone in about a second.

**R3 passes** (input-free dev room, LabBot mix 11/22, picks from the pickers A Rolento & Guile, B Ryu & Ken, Jurassic,
1 round of 30 s):

| Run | Build | Delay | Matches | Checkpoints equal | Rollbacks A / B per match (deepest) | Notes |
|---|---|---|---|---|---|---|
| r3b-d0-s2 | `ea6201cf` | 0 | 3 | 139 / 142 | | the 3 differ: `E8_voice` after rollbacks (fixed in `aa13fbab`); frame 0 equal (refdiff) |
| r3b-d2-s3 | `560422bf` | 2 | 5 | **705 / 705** | 16/0 (3), 0/16 (3), 0/21 (1), 0/0, 0/0 | every match: result at state frame 3028 on both, first fight frame 1228; frame 0 equal in all |
| r3b-d0-s4 | `560422bf` | 0 | 5 | **712 / 712** | 207/175 (4/3), 245/94, 350/27, 58/319, 47/336 (1-2) | battle work max 35 ms |

**The switch-over** (`f503a35f`): FRaccie's netcode deleted (see the commit); `Sidecar.cxx` 2,962 -> 366 lines.

**Widened sets** (after the switch-over):

| Set | Build | Delay | Rules | Picks (A v B), stage, bots | Matches | Checkpoints equal | Rollbacks A / B (deepest) | Battle work p50 / p99 / max (ms) |
|---|---|---|---|---|---|---|---|---|
| w1-d2-full | `c74d40a` | 2 | 3 x 99 s | Ryu & Ken v Guile & Sagat, Urban War Zone | 2 (match + rematch) | 658 / 658 | | |
| w2-d0-tekken | `77bdc8d` | 0 | 3 x 99 s | Kazuya & Nina v King & Heihachi, Mishima Estate floor 2 | 2 | 654 / 654 | 148/715 (2), 728/1141 (2) | 1.6-1.9 / 4.8-7.4 / 13-21 |
| w3-d2-mirror-pandora | `77bdc8d` | 2 | 3 x 99 s | Ryu & Ken v Ryu (costume 2, colour 4) & Ken (costume 3), Half Pipe floors 1/0, bots pandora v tags | 2 | 803 / 803 | | |

### The slow step

`FrameTimes` (`85102f88`, `0bb02209`, `c74d40a`, `3fe7071`) names every hitch's parts. What the runs show (two copies on
the 8-core laptop, other engineers' runs and builds beside them, load 5-47):

- **The predecessor's 135-269 ms steps are not seen on this build.** Over the delay-0 set r3b-d0-s4 (10 copy-matches,
  no frame record) the battle's own work (the session's Step plus the frame end's poll) peaks at 35 ms; in the Tekken
  set p50 1.6-1.9 ms, p99 4.8-7.4 ms, max 13-21 ms.
- What the largest battle frames are made of: a replay burst (one update costs 2-5 ms under Proton with two copies: 8
  replayed updates were 18 ms, the restore of the extras 3 ms), and **`ggpo_idle` stalls of 15-43 ms with nothing
  replayed** (GGPO's socket polling through Wine while the machine is busy: not the core's work). The first save of a
  battle costs 15-38 ms once (the rings' first records).
- With the lab's frame record on (`SFXT_LAB_FRAMES`), GGPO's save callback stalls 54-70 ms at a few frames: the record's
  file writes. Lab only.
- The 210-310 ms "worst work" of every match is the battle's last frame, all of it outside the battle (the scene's
  teardown on the way back to the menu): not a rollback cost.
- Hitches "outside the battle" (render, shell, the game's own frame) are about two thirds of all hitch lines at delay 2.

### Pacing at delay 0 (r3b-d0-s4, SF4's tuning: dead zone 0.75, gain 1/120, EMA 1/15)

The rift stays within +-0.5..1 frame, inside the dead zone, and the rollbacks pile onto one copy per match (350/27,
58/319, 47/336). Copy A sped up 397 ms and slowed 53 ms over the five matches, copy B slowed 344 ms and sped up 21 ms:
each copy only ever pays one way. `SFXT_PACE` (`77bdc8d`) and `SFXT_LIMITER_SKEW_PPM` (`2c7bb2bd`) are the knobs for R5.

### Shell backdrop (`75f31444`)

`menuBackdrop` named an art file that was never packaged, so the shell drew no ground of its own and the game's menu
showed through. Now `assets/brand/sfxt-ember-menu-background.png` (Ember's ink landscape in SFxT's red, made by
`scripts/brand/build-sfxt-brand.py` like the other brand files) is copied beside the sidecar: before/after in
`notes\sfxt\netplay-shots\r3b-backdrop-before-after.png`.

## 2026-12-03 night, Part 6: the costume merge, the library, smoothness and pacing; the handover

Merges after part 5: `217e8565` (`ember/costume-previews` a7401d98: costumes and custom colours end to end, the seat
payload, the pictures pass; its committed `__pycache__` dropped), `8a7d1764` (library `sfxt/lib` 2a7852bd3; SFxT's
`PictureShapes` get `ScreenTreatment::Clean`), `d7f5d57d` (`ember/game` 3f166764: the sound stub serial per category,
which two copies with different graphics settings need; no `src/sfxt/net` duplicate came back: only `VoiceLanguage.hxx`
is there, the inline-namespace `core` headers exist once, in `src/game/battle`), `511b96df` (`ember/costume-previews`
efef0323). Own commits: `213e4f05` (the costume pass also waits while `RoomBattles().Idle()` is false; `SFXT_DEV_EDIT`
moved out of the costumes module into `src/ember/DevRoom.cxx`; the F10 routing stays in the shell, which owns keys),
`8684ac8a` (the dev room asks again for a room that did not begin to open), `7d651da4`, `6ebb7dca` (the limiter's frame
cadence line `frames:`; a battle's times start after the session's own diagnostics reset), `0cde192a` (the pacer's new
default). `check_addresses.py` on `d7f5d57d`: Steam 183 checked, 183 passed, 11 absent; Community 193 of 193.

| Build | Tests | State |
|---|---|---|
| `097ebb9` (costumes a7401d98 + library 2a7852bd3) | 90: 89 passed, 1 skipped | green |
| `6ebb7dc` | 90: 89 passed, 1 skipped | green; the build of every run below |
| `0cde192a` (`511b96df` + the pacer default) | 91: 90 passed, 1 skipped | green; not run in a game yet |

**Costume regression rc-d0-costumes** (`097ebb9`, delay 0, A Rolento Custom 1 & Guile Swap, B Ryu Swap & Ken Alternate
Second, Jurassic, 3 matches of 1 round 30 s): 431 of 431 checkpoints equal; `sfxt-setting-diff.py`: 18 pointer dwords,
**0 value differences** in all 3 battles; copy A's costume pass started (155 pictures to take) and stepped aside for
the match. Both VS screens: not grabbed. The Custom 1 slot of this rig's save is the game's default (not edited), so
the payload's custom ids were not exercised beyond defaults.

### Smoothness (Kate: "fairly choppy", "a very sudden restore of a few frames")

`frames:` lines (the limiter's exit-to-exit interval, every 900 frames, every mode), laptop load 2-6, 0-1 other copies:

| Run | What | Fight windows: interval p50 / p99 / max (ms), over 20 ms | Start / end windows | Rollbacks A / B (all depth 1) |
|---|---|---|---|---|
| s1-d0-sf4pace | pair, delay 0, SF4 pacing (dead zone 0.75, gain 1/120) | 16.7 / 16.7-18.1 / 16.7-18.6, 0 | max 110-115 (first save) / 260-263 (teardown) | 1 + 0 / 382 + 411 |
| s2-d0-tuned | pair, delay 0, `SFXT_PACE=0.25,1/60,1/15` | 16.7 / 16.7-18.0 / 16.7-17.8, 0 | max 114-116 / 260-282 | 313 + 313 / 379 + 416 |
| s3b-offline | one copy, Ember loaded, offline Versus (the game's own update) | 16.7 / 16.7 / 16.7-17.7, 0 | max 113-186 | none |
| s3-offline (menu) | one copy at the main menu with the shell up | 16.7 / 16.7-18.0 / 38-50, 5-9 | | none |

- In a fight, netplay frames are as even as an offline Versus: no limiter skips, no long frames; the long intervals
  are the battle's first frames (the rings' first save) and the battle's last (the scene's teardown, 260-280 ms, outside
  the battle). What Kate saw is therefore not timing: with every rollback one frame deep and a flat cadence it is a
  frame shown from an older state, or presentation (pose, camera, effects) put back too far (see next steps 2-4).
- The menu with the shell shown doubles a frame every 2-3 s (5-9 intervals of 38-50 ms per 15 s): not looked into.
- **Pacing**: with SF4's tuning the rift rests at +-0.5 frame inside the dead zone and one copy takes every rollback
  (0:793); dead zone 0.25 and gain 1/60 split them 626:795 (44:56) with the rift EMA within 0.07 of zero and the same
  cadence. Adopted as the default (`0cde192a`). The largest rift (2.6-5.7 frames) is at the battle's start (the held
  first frames until both copies run).

### Handover: state and next steps, in order (superseded by part 7)

State: branch `ember/integration` at the commit that adds this section; last merged tips `ember/game` 3f166764,
`ember/costume-previews` efef0323, library `sfxt/lib` 2a7852bd3. **`0cde192a` (which contains `511b96df`) is built and its
unit tests pass (91: 90 passed, 1 skipped, `SfxtXliveCompatDiff`); `check_addresses.py` on it: Steam 183 of 183 (11
absent), Community 193 of 193. No game run has used it yet**: every run above used `6ebb7dc` (or earlier, as listed).

Rig (laptop, input-free; no display lock needed):
- sync and build: `scp` a bundle of `ember/integration` to `~/sf4/scratch/sfxt-int.bundle` (and an incremental
  `sfxt/lib` bundle to `~/sf4/scratch/sfxt-int-lib.bundle` when the library moves), then
  `bash ~/sf4/scratch/sfxt/int/int-sync.sh` and `cd ~; INT_HELPER=1 setsid nohup bash ~/sf4/scratch/sfxt/int/int-build.sh >
  ~/sf4/scratch/sfxt/int/build.out 2>&1 < /dev/null & disown` (log `~/sf4/logs/sfxt-int-build.log`; it takes the
  heavy-job lock and the model's guard lock itself). A single test timing out under load: rerun it alone with `ctest -R`.
- stage: `~/sf4/scratch/sfxt/int/int-pair.sh stage` (rig `~/sf4/scratch/sfxt/int/rig`; `RIG=~/sf4/scratch/sfxt/int/rig2`
  for the second rig, which has its own game copies).
- a set: `PICK_A=RLN/0/2,GUL/1/0,JUR/0 PICK_B=RYU/1/0,KEN/2/1,JUR/0 PAIR_TIMEOUT=1500 ~/sf4/scratch/sfxt/int/int-pair.sh
  run <name> <delay> <matches> [SFXT_DEV_RULES=3/99] [A_VAR=... B_VAR=...] [PIN_A=0-3,8-11 PIN_B=4-7,12-15]`; logs and
  frame records land in `~/sf4/scratch/sfxt/int/runs/<name>-{a,b}*`, the checkpoint comparison is printed at the end.
- a grab of a rig copy (takes the display lock for seconds): `~/sf4/scratch/sfxt/int/int-shot.sh <a|b> <name>`.
- the colour/costume single-copy test: `~/sf4/scratch/sfxt/int/colour-test.sh <name> <SFXT_FORCE_PICKS value>` (rig2).
- the proxy for R4: `~/sf4/scratch/sfxt/int/int-proxy.sh <file> <udp_impair.py options>` with
  `A_SFXT_DEV_GGPO_PROXY=Z:\home\kate\sf4\scratch\sfxt\int\rig\proxy-a.txt` on the run (written, not yet used in a
  successful run: the first attempt's room never opened, which `8684ac8a` now retries).
- the game's own settings per copy: `python3 ~/sf4/scratch/sfxt/int/set-config.py <rig>/data-<s>/documents/CAPCOM/SFTK/config.ini
  DISPLAY/Resolution=1920x1080 ...` (a `.base` copy of every rig config is beside it).

Next, in order:
1. On `0cde192a` (built, tests and addresses green): stage it (`int-pair.sh stage`) and run the delay-0 regression
   with a custom colour and a Swap costume (the `rc-d0-costumes` command above), every checkpoint equal and
   `python3 ~/sf4/bin/sfxt-setting-diff.py runs/<name>-a.log runs/<name>-b.log` at 0 value differences; grab both VS
   screens. Tell the coordinator the tip for the lab's back-merge.
2. Kate's "restore of a few frames": per rollback log the frame shown before, the frame loaded, the frames replayed in
   this tick and the frame shown after; a lab-build assert at Present that the shown battle frame never goes back (log
   both numbers). Which copy: the one that rolls back (s1: copy B).
3. An in-process full-rate frame grab through the game's own device (the costume branch's grab, `devgrab::Hook()` in
   `Sidecar.cxx` / `SFXT_GRAB`): record 20-30 s of the rolling copy, find frames that match an earlier one better than
   their predecessor (a k-frame jump back) and line them up with the rollback lines; frames into
   `notes\sfxt\netplay-shots\restores`.
4. The correction-size measure per rollback (fighters' positions and action, camera, live effects, HUD gauges before the
   load and after the replay reaches the same frame); presentation restored from an older ring entry than asked.
5. s3 again is done (offline Versus is flat); find why the main menu with the shell up doubles a frame every 2-3 s.
6. The display-settings sets (`set-config.py`: 1280x720 v 1920x1080, Aspect 16:10 / a 4:3 or 5:4 size, VSync on v off,
   BgDetail HIGH v MIDDLE, Shadows/MotionBlur off; FullScreen only under the display lock) and the shell at each size.
7. The crash-capture check (the library's capture installed in the sidecar or not; fault kinds each leave a line and a
   local dump) and the hang watchdog naming where the game thread is stuck (module+offset, and whether a rollback step,
   the limiter or helper I/O was in progress; it already reads `game::BattleDriver`'s heartbeat).
8. The `HudResync` teardown test (leave mid-round, the peer gone mid-rollback, the result screen, a rematch).
9. R4 with the two field profiles (90 ms +-15, loss 1 %, seed 11; 80 ms +-20, seed 7) through `int-proxy.sh`, plus the
   6.5 s and 9 s outages and `kill -9`.
10. R5 with `A_SFXT_LIMITER_SKEW_PPM=5000` (then on B), delay 2, 20 ms each way through the proxy: rift EMA under 1 within
    20 s, both copies slowedMs > 0 and spedUpMs > 0, rollback split within 40:60, limiter skips 0 (the `frames:` line).
11. The picture checks against Kate's observations (fireball trail and hit effect, hitstop, no teleport, camera) on the
    rolling copy, with the grab of step 3.

## 2026-12-03/04 night, Part 7: what the player sees across a rollback; the camera and effect fixes proven; R4, R5, display, robustness

Third integration engineer. Merges: `8227c47d` (`ember/game` 923eacf7, ReplayAudit), `ab997c96` (`ember/determinism-2`:
determinism-check's display axis), `fe40318a` (`ember/game` 9f82dfbb: the camera's state saved and restored with every
frame, E12, 49598767; the Vfx objects' links to their Eva effects, VfxEffectLinks, 8d35e24e; the lab's camera audit and
effect trace. Conflicts: `src/lab/SyncTestLab.cxx`, where the lab composes over BattleStack here, so the effect trace's hooks
commit in a transaction of their own after the stack's; `src/lab/LabOptions.cxx`, ReadFrameRecordSwitches kept and
SFXT_LAB_TRACE added). Every build green: 91 tests on c330f519 (90 passed, 1 skipped by design), 92 on fe40318a. Single
timeouts under load were each rerun alone and passed (`SfxtGameHashMasks`, `SfxtBattleFrameTimes`). `check_addresses.py`
on fe40318a: Steam 184 of 184 (11 absent), Community 194 of 194.

New tools (lab builds, docs/guides/DEV_SWITCHES.md):
- `SFXT_PRESENT_PROBE=1|2` (`src/lab/PresentProbe`): a save watch around the session's saves plus a look at every presented
  frame. It checks that the shown frame never goes back, that nothing is presented mid-replay, and that the state's clock
  matches the shown frame. It writes one `rollback:` line per rollback (shown before, loaded, replayed to, shown after; the
  correction of the frame shown next: fighters, poses, camera, timer, live Eva effects, orphans), `present: effects` every
  15 s and per battle, and a battle summary. With 2 it also dumps the view director per present (`tools/view-diff.py`).
- `SFXT_GRAB` `stream <name> <frames> [width]` (`src/sfxt/DevGrab`): every presented frame, read through the game's own
  device into one file, each tagged with its present number and the battle frame shown. `tools/frame-stream.py` finds
  pictures that jump back and lines them up with the probe's and the hitch lines. `tools/frame-pair.py` lines two copies'
  streams up by battle frame and measures how alike their pictures are.
- `frames: long frame N ms: game / battle / poll / limiter / present / ember / overlay` (game/FramePart, game/FrameLimiter):
  where a long frame's time went, from one limiter exit to the next.
- Dev room: `SFXT_DEV_DELAY=auto`, `SFXT_DEV_ROOM_TYPE=classic|arcade|king`, `SFXT_DEV_LEAVE=<s>|seat:<s>`.
- Scripts on the laptop (`~/sf4/scratch/sfxt/int`): `int-grabs.sh` (the copies' own grabs at log moments, and the
  stream), `run-display.sh` (each copy's own game settings), `run-r4.sh` (copy A's GGPO behind `udp_impair.py`),
  `crash-test.sh` (SFXT_DEV_FAULT kinds), `menu-sit.sh`, `proof.sh`. Copies of the new ones are in
  `D:\sf4-build\sfxt-int-scripts`.

### Kate's "very sudden restore of a few frames": the battle camera

Not a frame shown from an older state. Over every probed battle the shown frame never went back, nothing was presented
mid-replay, the state's clock always matched, and the frame streams had no picture jumping back on a rollback frame.
The flagged jumps were the game's own flashes, flagged on both copies at the same frames. At delay 0, GGPO rolls back
inside the call that has just played and saved frame F+1, so the player sees F (predicted) and then the corrected F+1;
the predicted F+1 is never shown.

It was the camera. Two copies' pictures of the same battle frame were identical at delay 2 (p3-d2: p50 0.00, p99 1.1 grey
levels). At delay 0 they drifted apart (p2/p4: p50 3.6-8.7, p99 47-50, max 51-58), as a sawtooth: a jump every few
frames, then a decay over about 5 frames. Frames 2912-2939 grew smoothly to 57.7, one copy's camera zoomed in and lower
than the other's with the fighters in the same poses (`notes\sfxt\netplay-shots\restores-camera-before-after-f2929.png`,
top row). The probe's corrections showed the view director's memento changing in 207-310 rollbacks per battle (up to
0.395) while fighters did not move. The view-dump diff put the camera memento's +0x10..+0x50 apart between copies
(largest 0.94). The lab found the cause: Camera::Detail::Actor had no memento and its easing stepped again in every
replayed update. Fixed in `ember/game` 49598767, merged in fe40318a.

The effects also leaked: 12 % of rollbacks left one or more extra live Eva effects after the replay, and orphans grew
across battles in one process (45, 83, 120 by battle 3). Fixed in 8d35e24e (VfxEffectLinks).

**Proof on fe40318a** (both copies 1280x720, A Rolento Custom 1 & Guile Swap, B Ryu Swap & Ken Alternate Second,
Jurassic, 1 round of 30 s, 3 matches per process, streams of match 1 on both copies; 2-3 other SFTK.exe on the laptop):

| Run | Pacing | Checkpoints | Picture A v B p50 / p99 / max | Rollbacks A / B per battle (deepest) | Camera changed in a correction | Extra effects after a replay | Orphans per battle |
|---|---|---|---|---|---|---|---|
| p3-d2 (old build, delay 2) | default | 140/140 | 0.00 / 1.1 / 12.9 | 8 / 11 | - | 1-2 | 1-2 |
| p2, p4 (old build, delay 0) | default | 286/286, 140/140 | 3.6-8.7 / 47-50 / 51-58 | 272-411 (1-6) | 207-310, up to 0.395 | 32-52 | growing |
| pr-new (delay 0) | 0.25, 1/60 | 420/420 | 0.11 / 1.49 / 2.29 | 294, 288, 396 / 364, 387, 384 (1-4) | 0 (one 0.002) | 0 | 0, 0, 0 |
| pr-old (delay 0) | SF4's 0.75, 1/120 | 429/429 | 0.05 / 0.81 / 1.73 | 128, 0, 0 / 236, 416, 408 (1) | 0 | 0 | 0, 0, 0 |

Effect pool per battle: peak 18-37, mean 1.9-3.8. Fighter poses still change by 0.09-0.58 per correction (1.8 at most);
that is the misprediction itself, drawn on the next frame.

**w4-full-proj** (fe40318a, delay 0, Ryu & Ken v Guile & Sagat, Urban War Zone, 3 rounds of 99 s, 3 full matches in one
process): **1037/1037 checkpoints**, Setting diff 0 value differences in all 3, results 1-2, 2-0, 2-1. Rollbacks
1283/1577, 810/792, 1768/1673 (deepest 4-5). Battle work p50 1.7-2.0, p99 3.6-4.8, max 13.9-23.0 ms. **Still open:** the
two copies' pictures differ in 362 of 1787 streamed frames by more than 3 grey levels (p50 1.39, p99 9.65, max 15.76).
The camera agrees; the differences are effect particles: smoke, lightning and a hit burst drawn on one copy and not, or
elsewhere, on the other (`ana/w4-pair`, `ana/w4-seq.png` on the laptop). Corrections show FEWER live effects after a
replay in 6-31 rollbacks per battle, never more. Orphans per battle 20-24, flat; on this stage they are probably the
stage's own Lua effects, which the audit cannot see. The control **w5-proj-d2** (same setup at delay 2: 18 and 110 rollbacks, 383/383) differs just as much (268 of 1527 confirmed frames, p50 1.04, p99 9.35, max 12.7). `frame-pair.py --logs` leaves out every frame a copy showed predicted (from the probe's rollback lines), so what remains is confirmed frames. The fighters, the HUD and the camera are equal; smoke, sparks and slash shapes are laid out differently (`ana/w5-proj-d2-pairc/pair-f2163-d12.7.png` on the laptop). So it is not the rollbacks: the effect particles took per-process randomness. Reported to the lab. `ember/game` 77062e65 seeds the Eva manager from the battle seed and makes the stage's own effects presentation; its proof is below (w4b/w5b).

### R4: impaired link (`run-r4.sh`, copy A's GGPO behind `udp_impair.py`; old build f58c476 unless marked)

| Run | Link | Delay | Checkpoints | Rollbacks A / B (deepest) | Depths (copy B) | Battle work p50 / p99 / max (ms) | Notes |
|---|---|---|---|---|---|---|---|
| r4-deep | 50 ms +-8 each way | 0 (forced) | 148/148 | 301 / 373 (5) | 3:119 4:237 5-6:9 7-8:1 9-12:3 | 1.3 / 8.3-11.6 / 26.7-34.3 | no hitch line names a replay of 5+ updates: deep bursts stay under the 12 ms budget |
| r4-p1 | 90 +-15, 1 % loss, seed 11 | Auto | 286/286 | game 1: 325 / 390 (7); game 2: 304 / 417 (6) | 5-6:278 7-8:17 (game 1) | 1.4 / 6.0-6.9 / 19.7 | Auto chose 1 for game 1, 3 for game 2 (see below); ping 182-184 ms |
| r4-p2 | 80 +-20, seed 7 | Auto (1) | 146/146 | 311 / 364 (7) | 4:147 5-6:138 7-8:9 9-12:14 | 1.5 / 5.6 / 24.2 | ping 163-165 ms |
| r4-harsh | 200 ms, 5 % loss, 2 s outage | Auto (1) | 140/140 | 487 / 515 (7) | 7-8:475 | 1.3 / 6.9 / 17.7 | "connection interrupted ... resumed"; 2,590 frames held at the prediction barrier; ping 415 ms; finished, no stuck session |
| r4-pic (fe40318) | 90 +-15, 1 % loss | 1 (forced) | 140/140 | 331 / 386 (7) | 5-6:242 7-8:52 | - | depth 6-7 picture check: corrections move fighters up to 0.52 and the camera at most 0.08 with them (no easing lag, no sawtooth); live effects differ in 7 / 16 corrections (both ways: what the corrected inputs did); orphans 0; sound not measured |

**Delay choice.** Auto's connection check runs over the room route; the proxy impairs only GGPO's socket, so the check saw 1 ms and recommended 1 for the first game. After it, Auto "follows this game's ping" (184 ms gives 3). A rig artifact, not the port's choice. The rule: SFxT's bands {100 ms, 33 ms/frame} (`SfxtGame.cxx`), SF4's {80, 70}, Balanced Auto 1..3. RTT 100: SFxT 1, SF4 2. RTT 120: 2 and 2. RTT 150: 3 and 2. RTT 184: 3 and 3. SFxT chooses lower than SF4 only between 81 and 100 ms.

### R5: pacing with a skewed clock (`SFXT_LIMITER_SKEW_PPM`, delay 2, 20 ms each way)

| Run | Skew | Checkpoints | Rollbacks A / B | Rift at the end (largest) | Slowed / sped up (ms) A; B | Cadence (fight windows) |
|---|---|---|---|---|---|---|
| r5-skew-a | A +5000 ppm (slow) | 415/415 | 0 / 2 | +0.03 / +0.36 (1.7 / 2.4) | 27 / 59; 872 / 21 | A p50 16.8 (its slow clock), B p50 16.7 p99 17.8 |
| r5-skew-b | B -5000 ppm (fast) | 446/446 | 7 / 0 | -0.22 / +0.31 (1.7 / 2.2) | 46 / 152; 932 / 33 | both 16.7, limiter skips 0 |

The rift stays bounded (under 0.5 frame at the battle's end), both copies slow and speed up, no limiter skips, no visible slow-down. The rollback split is not judged at delay 2: there are nearly no rollbacks.

### Display settings (Kate: "test at differing resolutions")

| Run | A | B | Delay | Checkpoints | Setting diff |
|---|---|---|---|---|---|
| r3b-d0-probe | 1600x900 | 1280x720 | 0 | 426/426 | 0 value differences |
| x1-quality | 1280x720, VSync ON, BgDetail LOW, shadows OFF, motion blur OFF | 1920x1080, VSync OFF, HIGH, ON, ON, MSAA "4X" (the game took none: multisample 0) | 0 | 140/140 | 0 |
| x2-aspect | 1024x768 4:3 | 1280x720 16:9 | 0 | 140/140 | 0 |
| x3-aspect1610 | 1280x800 16:10 | 1600x900 AUTO | 2 | 140/140 | 0 |
| x2b-aspect (da7217c0+) | 1024x768 4:3 | 1280x720 16:9 | 2 | 140/140 | 0 (the screen adjust left out) |

The graphics-quality voice handle fix (eb6628c6) holds: x1 differs in every quality setting and stays equal. **The screen adjust** (Setting +0xC0/+0xC4, ScreenSettings +4/+8 less/more 100 on a window that is not wide) is now each machine's own (da7217c0). Its one reader in the Steam corpus is the HUD cockpit's bar placement (S 0x84B800: the "_y" of two root clips and a 1280x106 rect at +0xC4 + 570). No simulation reader was found. Forcing 0/0 had put a 4:3 copy's HUD inside the 16:9 band. Same frame 2100, 4:3 v 16:9: `notes\sfxt\netplay-shots\resolutions\x2b-4x3-v-16x9-f2100.png`. The 4:3 view frames wider with its HUD at the window's edges; the fighters' poses are identical. Shell shots at each size (room table, VS, fight, result) are in `notes\sfxt\netplay-shots\resolutions`. **Not done:** fullscreen (it needs the display lock and a display mode change), a resolution change in the game's options while Ember is up (device reset: no way to reach the options without input), Home, picker, notice pages and fight chat at each size (the input-free rig reaches only the room), and the editor visit at a non-720p size.

### Robustness

- **Crash record** (2b3b1998, review rework 19d4294d): every kind leaves a `crash:` line and `sfxt-crash.log` (header, registers, code bytes, callers), and a fault with a context leaves a local dump (none are sent). Proven with `SFXT_DEV_FAULT` on rig2: av, thread, heap (0xC0000374), stack (0xC00000FD; the dump is now written by the record's own thread), abort, terminate, purecall, parameter. Hang: "hang: game thread stuck for 5 s at ntdll.dll+d410 in the overlay's present (costumes, the sidecar's frame work); updates 0, frame ends 866" plus the callers. The purecall caller after the rework read "?+ffffffff" (fixed in the next commit; re-proof below). Follow-up: the handler chain is SFV's almost line for line; a library recorder both products configure belongs in the library.
- **Leave mid-round** (r7-leave30, B `SFXT_DEV_LEAVE=30`, about 10 s into the fight): B back at the main menu with the shell; A "This table's game was cancelled", back in the room; no crash. **Opponent killed mid-fight** (r7-kill, B's wineserver killed 12 s into the fight, delay 0): A "Connection unstable. Playing on prediction", then after the 8 s tolerance "Opponent disconnected. The match is over.", back to the shell; 66 checkpoints, no crash. HudResync: the unit test now proves a freed cockpit is never touched by the next battle's loads (500468ff); no field test tagged after a teardown.
- **Kick while in the colour editor** (r7-editor: A `SFXT_DEV_LEAVE=seat:25`, B `SFXT_DEV_EDIT=point,3`): NOT exercised.
  The dev room readied at once and the match began before B's editor visit could start (B never entered the editor);
  the match was cancelled cleanly when A left (B: "This table's game was cancelled", back in the room). Needs
  `SFXT_DEV_EDIT` before the Ready (a dev-room hold) to test properly.
- **Rematch in place with a changed payload:** not tested.
- **Menu doubled frame (s3):** found and it is ours. The costume pass takes its pictures inside the present: `frames: long frame 78-98 ms: ... present 76-95` every 2-3 s while it runs (menu-sit A at 1024x768, 91 pictures in 4 minutes). With the pass done the menu is flat (B at 1920x1080: p99 16.7). The readback and the two PNG encodes (the source and the framed picture, `SfxtCostumes.cxx` TakePicture, `SfxtLookCache.cxx` WriteLook) run on the game thread. Fix owed: keep the readback on the game thread, and do the encode and write on a worker that reports back to the pass. The pass runs once per game data (155 pictures).
- **Arcade units board unattended** (`SFXT_DEV_ROOM_TYPE=arcade`): 2 matches, 286/286. The room shows the units board ("INSERT COIN" units, the team faces): `notes\sfxt\netplay-shots\arcade-units`.

### Review (thermo-nuclear, by a subagent over this line's commits) and what was fixed (19d4294d)

The crash record now writes its file before any lock or heap and its dump on its own thread. One stack scan serves both modules. FramePart owns the heartbeat; the watchdog reads atomics only, with RoomBattle publishing its phase. Probe and grab use one tag type, composed in the sidecar; the view dump is kept in memory. DevRoom's delay is an optional and the leave a typed plan (the leave clock started at every match before). VersusLaunch has one compared-ranges table. The fault injection moved to the lab. The non-compiling commit was squashed with its fix. **Still open from the review:** a library crash recorder shared with SFV; DevGrab's stream has no destructor; PresentProbe still holds four concerns in one class.

### Late additions (merges 335562ce, 8ece1cef; builds green: 92 and 93 tests, single load timeouts pass alone; addresses Steam 184/184, Community 194/194)

- **`ember/game` 510b59df + 77062e65** (the Vfx group records, the stage's effects as presentation, the Eva seed from the
  battle seed). Proof on UWZ, Ryu & Ken v Guile & Sagat, 1 x 99 s:

  | Run | Delay | Copies | Checkpoints | Fewer / more effects after a replay | Confirmed frames over 3 grey levels | Battle work p50 / p99 / max | Hitches per battle |
  |---|---|---|---|---|---|---|---|
  | w4 / w5 (before) | 0 / 2 | 1280 both | 1037/1037, 383/383 | 6-31 fewer per battle | 361/1777, 268/1527 | 1.7-2.0 / 3.6-4.8 / 14-23 | 1-2 |
  | w4b / w5b (both pairs at once: load) | 0 / 2 | 1280 both | 500/500, 349/349 | 0 (one depth-7/8 battle: 2 fewer, 1 more) | w5b 42/1276 (p50 0.03, p99 5.76) | 3.0-5.3 / 10-18 / 26-59 | 28-253 |
  | w4c-alone (8ece1cef) | 0 | 1280 v 1600 | 381/381 | 0 | 260/1447 (different sizes: not comparable) | 1.9-2.0 / 4.8-6.4 / 13.7-25.9 | 2-5 |

  The w4b/w5b step cost was the load of two pairs at once, not the fix: alone it is back to normal. The pictures of
  confirmed frames at equal size dropped from 268 of 1527 differing to 42 of 1276; not zero (w5b frame 2100, right half,
  not inspected). The w4b stream was not written (a harness slip).
- **The native-Windows "hang in the frame limiter"** (costume lane, `D:\sfxt-test\costumes\runs\win1r`, `win1r2`) was
  Ember's first start: HelperProcess::Start -> CreateProcessW of sf4-net.exe on the game thread, inside the overlay's
  present, which runs inside the game's frame end. Symbolised with the costume build's PDB: frames under
  `EmberHost.cxx:102` StartHelper and `HelperProcess.cxx:37`; the shim engine (apphelp) on the second start's stack. One
  start stalled about 5 s and went on; the other never returned. Fixed in 0b9ace6c: the process is made by a worker, the
  game thread polls (`HostState::StartingHelper`) and logs the time ("started sf4-net.exe (pid N) in 106-115 ms" on
  Proton). The frame limiter's arithmetic is not involved. Not reproduced on Windows: the desktop was short of memory.
- **`ember/costume-previews` 762d637b** (cut-out figures): merged. On the laptop the pass (cache format 3, 155 to take)
  stepped aside for the room battle after one picture. Not done: a look at the team page in the live game at 1280x720
  and 1600x900 (it needs input).

### State and next steps, in order (part 7's handover; superseded by part 8)

State: `ember/integration` at the commit that adds this section. Merged: `ember/game` c6c74f3c (77062e65 and 510b59df included), `ember/determinism-2` 4534cea5, library `sfxt/lib` 2a7852bd3 (unchanged). Laptop rigs: `~/sf4/scratch/sfxt/int/rig` and `rig2`, both staged with the last build. Kept runs: `runs/`, frame streams and grabs `keep/` (several GB: prune once read), analyses `ana/`.

1. Read the proof of 77062e65 (w4b/w5b, below). If it holds, Kate's three picture complaints (camera, effects coming back, effects
   missing or different) are closed for the product; if not, revert that merge's 77062e65 part as the coordinator asked.
2. Move the costume pass's PNG encode and write off the game thread (the menu's 76-95 ms frames every 2-3 s while it
   runs); keep the readback on the game thread.
3. The kick-in-the-editor test with a dev-room hold before the Ready; the rematch in place with a changed payload; a
   HudResync field test (a tag after a teardown in the next battle).
4. R4 with the proxy on the room route as well (so Auto's first game sees the impaired ping), and a 90 ms RTT point to
   settle SFxT's band (1 frame) against SF4's (2) there.
5. Fullscreen, a resolution change while Ember is up (device reset), the shell's pages at each size and the editor at a
   non-720p size: these need input and the display lock.
6. Review leftovers: a library crash recorder both SFV and SFxT configure; DevGrab's stream closed on exit; PresentProbe
   split by concern.

## 2026-12-04 night, Part 8: native Windows, Windows v Proton, floor changes, the pictures' writer, sound, Auto's bands

Fourth integration engineer. Merges: `0d94f8fb` (`ember/game` 85c0d3b4: bot profiles, the coverage line, the Eva stage
slots and seeds), `8d582782` (a405704e: `GameBattle::SetSignalWatch`), `9b7292c8` (d889dd65: named stage signals, the
camera's E12 padding), `0489c599` (e2f24dc3: sword trails and visual cancel requests restored with the frame). Every build
green on the laptop (93 tests; `SfxtOnlineBuildRows` timed out twice under load and passed alone in 0.8 s; one build
made no receipt because a tool wrote into the tree while it built: run tools from copies, not from the build tree).
`check_addresses.py`: Steam 184 of 184 (11 absent) and Community 194 of 194 through 9b7292c8; after 0489c599 Steam 187 of
187 (11 absent), Community 197 of 197. Builds run in games: 8ece1cef (the inherited tip), 7ecd1d2d, 31e1e985, 38d59c8e,
addf7870, f6bfab96, 44c07083, bb95ea9e.

New tools and switches: `lab/NetplayCoverage` (the coverage line in room matches, with `coverage: frame F: <key>` per
event), `SFXT_LAB_SOUND` in room matches (every play, real start and stop), `SFXT_DEV_RECOLOUR`, `tools/sound-pair.py`,
`tools/event-pair.py`; desktop `laptop-setup\windows\sfxt-int-run.ps1` (starts, runs, streams, picks), `sfxt-wvp.sh`
(Windows v Proton through the real room and helpers), `sfxt-pass-win.sh`; laptop `~/sf4/scratch/sfxt/int/cov2.sh`
(a set with the probe, sound log and streams of match 1), `wvp.sh`, `pass-proof.sh`, `sheet.py`, `pairat.py`,
`queue-*.sh`. `int-grabs.sh` grabs the room 1 s after the seat (5 s caught the match's black load), and a set moves
the last run's log away before the grabber starts (it read the old log's lines).

### Item by item

| Item | Verdict | Evidence |
|---|---|---|
| 1. Rebuild, tests, addresses, delay-0 regression | done | 8ece1cef already built (93 pass); q1-d0-reg 3 matches 431/431, every rollback depth 1, shown frame never went back (1-round 30 s matches: all three ended by time over) |
| 2a. Native Windows starts | **20 of 20** to the shell at the main menu | `started sf4-net.exe` in 281 ms once, then 15-31 ms; main menu 10.9-13.9 s, shell 16.2-21.4 s after the launcher; no 5 s line, no hang, no crash (`D:\sfxt-test\int\runs\starts*.out`) |
| 2b. Windows v Proton netplay | **works, checkpoints equal** | w1-d2 563/563, w2-d0 732/732, w3-floors-d0 362/362 with two floor changes; results agree, both back in the room; pictures of confirmed fight frames: w2 9,766 at p50 0.19 / p99 1.73, w3 p50 0.27 (16 fight frames over 3; the rest of the 733 over 3 are the outro after the result, which the two copies play at different times) |
| 2c. Sparks and auras on Windows | **drawn**, as on Proton | the same frames side by side (Windows below): `netplay-shots\wvp\w2-effects-proton-top-windows-bottom.png`; 3 frames of 9,766 differ by more than 3 grey levels: a burst laid out differently (frame 4642) |
| 3. The costume pass's stutter | **fixed** (ffc2c99a, d57799a9, addf7870, bb95ea9e) | native Windows pw1/pw2: grab 15-20 ms in the game's frames, encode and write 53-59 ms on the writer's thread; menu windows p50 16.7, p99 16.7-17.0, max 29-46 ms, 3-6 frames over 20 ms per 900 (each: the game changing the editor's model 22-26 ms plus the grab's readback 10 ms in the present); none of the 76-95 ms frames. Steps aside for the room match (pw1, pw2) and resumes after it (pw2 on addf7870: 27 pictures after the match; pw1 before the fix: none, the seat counted post-match as a match on its way). pw3 on 0489c599 (the pass moves on once the frames are taken): 31 pictures in 150 s, windows p50/p99 16.7, the longest frames the game's own (entering Customize 53-77 ms, "game" part) |
| 4. Unverified list | see "The unverified list" | |
| 5. Sound under rollback | **one defect** (core, to main) | see "Sound" |
| 6. Auto at 81-100 ms | **SF4's bands** (38d59c8e) | see "Auto delay" |
| 7. Review items | done | DevGrab's stream destructor, PresentProbe split by concern (31e1e985); a library crash recorder: described for main, not done. Two thermo-nuclear reviews of this part's commits (subagents); findings fixed in d57799a9 and bb95ea9e (see "Review") |

### Floor changes ("wall breaks"): found, fixed, proven

No Ember battle could change floor. The Setting's stage group is {descriptor, floor, 0, gate}; the game's own Versus stage
select (S 0x9A8A70) builds {stage, 0, 0, 1} and clears the gate when a floor is chosen; Flow::Main::RoundOver asks
S 0xBB4FC0, which needs a KO, the gate and a next floor. VersusLaunch wrote 0 into the gate (FRaccie's FillRequest did too).
12206e57 adds the typed floor choice (All floors, the default, or a fixed floor, as the original), the gate in
`BattleLaunch`, `game::StageGroup` and the picker's Floor row (All floors first). Decided by the coordinator, reversible.

| Set | Build | Stage | Profiles A v B | Delay | Rules | Result (rounds) | How rounds ended | Floor changes | Checkpoints | Confirmed pictures |
|---|---|---|---|---|---|---|---|---|---|---|
| f1-floors-bo3 | 38d59c8e | MSR all floors | standard v idle | 0 | 3 x 99 | 2-0 (2) | KO, KO | 1 (frame 4094, both copies) | 281/281 | 6,354 frames p50 0.12; the change's 121 frames 0.00 |
| f2-floors-bo5 | 38d59c8e | MSR all floors | standard v idle | 0 | 5 x 99 | 3-0 (3) | KO x 3 | 2 (3931, 6911): floor 1 -> 2 -> 3 | 381/381 | 9,313 frames p50 0.08; both changes' windows at most 1.14 |
| f3-floors-jur | 38d59c8e | JUR all floors | corner v tags | 0 | 3 x 99 | 1-2 (3) | KO, KO, KO | 1 (JUR has two floors; round 2's KO ends on RoundResultDemo) | 388/388 | |
| k4 (new build) | 38d59c8e | MSR all floors | throws v fireballs | 0 | 3 x 30 | 2-1 (3) | time over (Finish to RoundResultDemo 123 frames, no floor change), KO (floor change), KO | 1 | 299/299 | |
| k5 (new build) | 38d59c8e | HFP all floors | pandora v standard | 0 | 3 x 99 | 1-2 (3) | KO (floor change), KO (last floor), round 3 ran 93 s | 1 | 479/479 | |
| z2-final-floors (the last build, 0489c599) | 0489c599 | MSR all floors | standard v tags | 0 | 3 x 99 | 1-2 (3) | KO, KO, KO | 2 (3015, 6441) | 375/375 | rollbacks 1175 / 1249, up to 7 deep; sound keys 1016 on both |
| w3-floors-d0 (Windows v Proton) | 38d59c8e | MSR all floors | corner (laptop) v pandora (Windows) | 0 | 3 x 99 | 1-2 (3) | KO, KO, KO | 2 (3472, 6502) on both | 362/362 | three floors equal on both: `netplay-shots\wvp\w3-floors-proton-top-windows-bottom.png` |

Pictures of the three floors on both copies: `netplay-shots\floors-f2-bo5-three-floors.png`. **A rollback across the
change cannot happen**: from the KO to the next round's Fight every frame ignores the players (`InputsIgnored`), and the
session tells GGPO (`ggpo_set_inputs_ignored`), so nothing is predicted there. The nearest: rollbacks in the 60 frames
before each KO (B: 5, 6, 1), every checkpoint equal after.

### The coverage sets

Profiles from ember/game 85c0d3b4. Sets on 7ecd1d2d logged the coverage flows but not the signals' names; the floor
change was impossible on every build before 12206e57 (the gate).

| Set | Build | Stage | Profiles A v B | Delay | Rules | Matches: result (rounds) | Checkpoints | Rollbacks per battle (deepest) |
|---|---|---|---|---|---|---|---|---|
| c1-d0-msr | 8ece1cef | MSR/0 fixed | mix v tags (old) | 0 | 3 x 99 | 2-0, 1-2 | 709/709 | 1083-1698 (1-7) |
| u1-d2 | 7ecd1d2d | UWZ | standard v supers | 2 | 3 x 99 | 2-0, 2-1 | 562/562 | 0-2 |
| u1-d0 | 7ecd1d2d | UWZ | standard v supers | 0 | 3 x 99 | 2 matches, 1-2 last | 589/589 | 762-1895 (1) |
| k1-corner-msr | 7ecd1d2d | MSR/0 fixed | corner v corner | 0 | 3 x 99 | 2-0, 2-0 | 854/854 | 412-1274 (7) |
| k2-assault-tags-hfp | 7ecd1d2d | HFP/0 fixed | assault v tags | 0 | 3 x 99 | 1-2, 2-1 | 788/788 | 1086-1935 (7) |
| k3-supers-crossarts-jur | 7ecd1d2d | JUR/1 fixed | supers v crossarts | 0 | 3 x 99 | 0-2, 2-0 | 566/566 | 1492-1676 (7) |
| k4-throws-fireballs-timeover | 7ecd1d2d | MSR/1 fixed | throws v fireballs | 0 | 3 x 30 | 0-2, 1-2 | 496/496 | 796-1840 (5) |
| k5-pandora-standard | 7ecd1d2d | MSR/2 fixed | pandora v standard | 0 | 3 x 99 | 2-0, 2-0 | 549/549 | 589-1139 (4) |
| k6-recolour | 7ecd1d2d | UWZ | standard v standard | 2 | 1 x 30 | 1-0, 0-1 | 285/285 | - |
| w1-d2 (Win v Proton) | 7ecd1d2d | JUR/0 fixed | corner v pandora | 2 | 3 x 99 | 0-2, 2-0 | 563/563 | 0 / 4 (2) |
| w2-d0 (Win v Proton) | 7ecd1d2d | JUR/0 fixed | corner v pandora | 0 | 3 x 99 | 1-2, 1-2 | 732/732 | 1430-1562 / 792-800 (1-3) |
| r6-rtt90-d1 | 7ecd1d2d | HFP/1 fixed | standard v tags | 1 | 3 x 99 | 2-1 | 489/489 | 2167 / 2222 (5) |
| r6-rtt90-d2 | 7ecd1d2d | HFP/1 fixed | standard v tags | 2 | 3 x 99 | 1-2 | 457/457 | 1767 / 1794 (7) |

How rounds ended: no "MatchDrawDemo" or "RoundDoubleKODemo" in any coverage line, so no draw and no double KO was reached;
q1's 1-round 30 s matches ended by time over (frame 3028 = first fight frame + 30 s). A KO plays about 360 frames from
Finish to the next request, a time over about 120 (k4 round 1). The coverage line names only the stage's own signals
(TORNADO, BLOW, COMBO, KO, BOUND_S/L, FLOOR_START, *_FALLING/_LANDING) and the flow; tags, Cross Assault, Pandora, supers
and gems never appear in room matches, and the Match director's tallies are not logged (sent to main). Tags, supers and
Cross Assault were therefore seen in pictures only (k2, k3 sheets), not counted.

### Pictures of the same confirmed frames, two copies at equal size

| Run | Delay | Frames | p50 / p99 / max (grey levels) | Over 3 | What differs |
|---|---|---|---|---|---|
| u1-d2 (UWZ, after 77062e65/735006cf) | 2 | 1,488 | 0.00 / 0.00 / 0.00 | 0 | nothing (was 42 of 1,276 on w5b) |
| u1-d0 (UWZ) | 0 | 1,484 | 0.10 / 1.47 / 1.86 | 0 | motion blur on a fighter on one copy only, the frame after a depth-1 rollback (frame 1925: copy A blurs Ryu, B does not): presentation, the blur's previous pose after a replay; not reported as a desync |
| w2-d0 (Windows v Proton, JUR) | 0 | 9,766 | 0.19 / 1.73 / 3.25 | 3 | an effect burst laid out differently (frames 2975, 4642, 9028) |
| f1, f2 (MSR all floors) | 0 | 6,354, 9,313 | 0.12, 0.08 / 2.93, 2.74 / 3.95, 5.28 | 66 in f2 | the KO screens' slow motion at the round's end (frames 9444-9446, left half) |
| t1-trails-d1 (0489c599: e2f24dc3's trails; Yoshimitsu & Vega v Rolento & Ibuki, UWZ, delay 1, A's GGPO 50 ms each way: depths 2:721 3:936 4:54 5-8:8 on A) | 1 | 3,083 | 0.00 / 7.29 / 14.96 | 68 | only around the two KOs (frames 2976-3047, 7125-7154): the K.O. banner's animation is at another point on each copy (`netplay-shots	1-ko-banner-f3005.png`); the sword trails and every other effect match; 289/289 checkpoints, 2-0 |
| r6-rtt90 (HFP, 100 ms RTT) | 1, 2 | 5,452, 7,921 | 2.79, 2.49 / 8.79, 5.74 / 17 | 2,409, 3,163 | The Half Pipe's crowd: the stage's people are live-only presentation since E8 and drift apart between copies when rollbacks are many; the fighters' half (left) stays at 0.1-0.2 |

### Sound under rollback (SFXT_LAB_SOUND, tools/sound-pair.py)

Real starts per battle keyed by (stub frame, category, sheet, cue); "only here": a key the other copy never started
(a predicted frame's sound, all of them inside a rollback of that copy); "restarted": a key started more often on one copy.

| Run | Delay, RTT | Real starts A / B per battle | Keys on both | Only on one copy | Restarted on one copy | Rollback depths |
|---|---|---|---|---|---|---|
| u1-d0 | 0, LAN | 691/691, 913/911 | 690, 909 | 0 | 3 (A), 1 (B) in battle 2 | 1 only |
| k1, k2 | 0, LAN | 819-1197 each, equal | all | 0 | 0 | up to 7 |
| k3 | 0, LAN | 1327/1329, 820/821 | 1326, 820 | 2, 1 (B) | 0 | up to 7 |
| w1-d2, w2-d0 (Win v Proton) | 2 and 0 | 791/791, 619/619 (w1) | all | 0 | 0 | up to 3 |
| r6-rtt90-d1 | 1, 100 ms | 1621/1617 | 1605 | 12 / 10 | 2 / 0 | up to 5 |
| r6-rtt90-d2 | 2, 100 ms | 1502/1501 | 1498 | 2 / 3 | 2 / 0 | up to 7 |

No confirmed sound is missing on either copy. Sounds of predicted frames are heard on the rolling copy only (0-2 per
battle on a LAN, 10-12 at delay 1 and 100 ms). **Defect (core, sent to main):** a sound with no cue length (cat 5, sheet 2
cue 2: its stub never ends) that the game stops in a frame's first play is started AGAIN after a depth-1 rollback that
replays that frame: the replay does not repeat the stop, Sync finds the stub alive and starts a new real sound (u1-d0 A,
frames 7361-7368: "real 02df0005 follows stub 0102ff05 of frame 7361 ... started at frame 7368"). Deep rollbacks (6-7 in
k2, r6-d2) started nothing twice beyond that.

### Auto delay between 81 and 100 ms

Two copies on The Half Pipe, A's GGPO behind `udp_impair.py --delay 45 --jitter 5` (ping 100 ms median, 113-115 p95),
forced delays (the proxy is on GGPO's socket only, so Auto's room-route check would see the LAN):

| Delay | Rollbacks A / B | Depths (A) | Mean depth | Corrections a player sees (fighter moved > 0.1) | Fighters moved in |
|---|---|---|---|---|---|
| 1 | 2167 / 2222 | 1:276 2:1252 3:577 4:59 5-6:3 | 2.2 | 31 / 23 | 151 / 127 |
| 2 | 1767 / 1794 | 1:1239 2:450 3:44 4:7 5-6:20 7-8:7 | 1.4 | 5 / 3 | 42 / 43 |

Delay 1 is not clearly fine: SFxT now uses SF4's bands (38d59c8e; the reason is in `SfxtGame.cxx`).

### The unverified list

| Check | Verdict | Evidence |
|---|---|---|
| Rematch with a changed seat payload | launches with the new payload on both copies | k6: B's Ken Custom 1 (save ids 24...) in match 1, `SFXT_DEV_RECOLOUR=0,0` before match 2: the Setting's chara info for slot 2 has ids 24.0... in battle 1 and 0... in battle 2 on BOTH copies; Setting diff 0 values in both; 285/285. This run predates rematch in place (EMBER_MATCH_FLOW.md); a changed payload still cannot go on in place |
| The six room/VS/result screenshots with an edited colour | taken | `netplay-shots\k6-edited-colour\` (the room 5 s after the seat was the match's black load: the grabber now waits 1 s; the room after the set, the VS screen with the purple Ken on both copies, fight, result) |
| The host leaves, kicks or closes while the guest is in the colour editor | no crash, no stuck state; the visit stays the player's | `SFXT_DEV_HOLD`, `SFXT_DEV_LEAVE=seat:/kick:/close:` (f6bfab96, 44c07083, bb95ea9e). Leave: the guest becomes the room's leader (term 2), stays in the editor and in the room. Kick: "You were removed from the room", the helper closes the room, the guest stays in the editor (grabs `keep/r8-editor-kick` on the laptop). Close (0489c599): "The room was closed.", the helper closes the room, the guest stays in the editor. Leaving the editor after it (the way back to the shell) needs presses: not run |
| Fullscreen, a resolution change while Ember is up | NOT DONE | needs input and the display lock |
| The shell's pages at 1280x720, 1600x900, 1920x1080 | NOT DONE | needs input |
| The editor at a non-720p size | NOT DONE | needs input |
| UWZ same-size delay-0 stream | done | u1-d0 above |
| w5b frame 2100's particles | a counter hit's burst, drawn as red debris and purple lightning on one copy and a white-yellow flash on the other (`netplay-shots\w5b-f2100-counter-burst-before-reseed.png`): the hit spark's particles took each process's own random numbers. Superseded: u1-d2 (same setup on the build with 735006cf) has no frame over 0.00 |
| The purecall record re-run | works | `crash: kind=purecall ... message=pure virtual call`, callers SfxtSidecar.run.dll+d961 and +8da1 (no more "?+ffffffff"); two stack words that point outside any module print as "?+1005e8" |

### A whole first start on native Windows (pw4, 0489c599, empty picture cache)

155 looks in 392 s, none given up; the backdrop made from 39 grabs once, every picture framed again by the writer; the menu's
900-frame windows p50 16.7 and p99 16.7 throughout (one 19.6), the longest frames the game's own (Customize's model loads,
32-79 ms, 3-6 per window), and 16.7-16.8 at most once the pass and the framing are over. `ember/training` ce50f7f5 (a
backdrop that cannot be made tried again every frame, 300 ms each) patches the old FrameLooks and does not apply here: the
framing is one writer job asked once per process, so its retry cannot happen on this line; when training merges, take this
side of SfxtLookCache.cxx.

### Review (two thermo-nuclear passes by subagents over this part's commits)

Fixed: a LookGrab called again on a finished grab while the writer was full (it reset the two-backdrop grab); a late
report completing the next grab of the same look; the backdrop's six-state enum and the recrop queue (now one writer job);
no PNG encoded on the game thread even when the writer's thread cannot start (then no pass); `.part` files swept; the frame
stream's destructor drains without waiting; one floor-choice type for both layers (`game::Floors`, private parts) carried
by `BattleLaunch`, one list of a stage's choices (`roster::FloorChoices`); a Floor step on a one-floor stage; the dev room's
leave grammar, a departure that resends until it takes, the hold as a deadline; stale words. Left, described for their
owners: the coverage watch's request offset is copied from SyncTestLab (`Coverage::WatchFlow` would own it, the lab's);
`SoundLine` is a third logging trampoline because `SoundLog::Sink` is a raw function pointer (core); the Python tools parse
the probe's lines with three regexes (one `tools/sfxtlog.py` would serve all); the pass's lifecycle is five fields in
`SfxtCostumes` (a variant would hold it); the pick file has no version, so an old file's `floor: 0` on a multi-floor
stage reads as fixed floor 1 (what it meant: the old builds never changed floor).

### State and next steps, in order

State: `ember/integration` at the commit that adds this part; merged `ember/game` e2f24dc3, library `sfxt/lib` 2a7852bd3
(unchanged). Last build 0489c599 (94 tests). Laptop rigs `rig` (0489c599) and `rig2` staged; rig configs at 1280x720 on
both copies; rig2 copy B's save holds the costume lane's edited Ken (Custom 1 = 24). Desktop rig `D:\sfxt-test\int`
(game copy, `ember\` with 0489c599, `documents-base`). Kept: laptop `runs/`, `ana/` (pair PNGs and TSVs), the grabs; the
streams are deleted.

1. The core's sound defects (sent to main): a no-length stub stopped in a frame's first play restarts after a replay of that
   frame (cat 5 sheet 2 cue 2, cat 7 sheet 13 cue 11); a cue -2 sound played in a frame a restore puts back never plays
   (k5: cat 6/8 sheet 1 cue 95). Re-run `tools/sound-pair.py` on a delay-0 set once fixed: "restarted" and "only here,
   no rollback near" must be 0.
2. The coverage line in room matches names only the stage's signals and logs no director tallies (sent to main); until it
   does, tags, Cross Assault, Pandora and supers are seen in pictures only.
3. Presentation that differs between copies under rollback (not desyncs; each its owner's call): the K.O. banner's
   animation phase (t1: NOT a defect, closed 12-04 by the core's tenth engineer, EMBER_ROLLBACK_INGAME.md: the
   announcer is asked about a second into the Finish scene, on frames no load targets, so no replay touches it, and its
   Flash movie then plays on its own clock; two copies with different pacing show it at different phases for the same
   battle frame, each smooth on its own screen. Picture compares expect the banner window, from the K.O. to the next
   round's start, to differ between copies), motion blur the frame after a depth-1 rollback (u1-d0 f1925), The Half Pipe's crowd when rollbacks
   are many (r6).
4. Needs input (laptop, display lock): fullscreen; a resolution change in the game's options while Ember is up; the shell's
   Home, room, units board, picker, team page with cut-outs, notice pages and fight chat at 1280x720, 1600x900,
   1920x1080; the editor at a non-720p size; leaving the colour editor after a kick or close (presses: `SFXT_PRESS` with
   Back, 0x80) to see the removal notice.
5. Floors: Kate's confirmation of All floors as the default (the coordinator decided it, reversible); the training
   branch's launch should default to All floors (`SFXT_FORCE_STAGE=CODE`).
6. A Windows-v-Proton set with a Pandora activation located by frame (the coverage line cannot name it yet) to close the
   aura question beyond the pictures (w2/w3 show the auras and sparks drawn alike).
7. The pass's long frames left: the grab's readback and cut-out solve take 10 ms in the present on 3-6 frames per 900;
   moving the solve to the writer would leave only the readback.

## 2026-12-04 night, Part 9: the camera hashed, fight chat, the shell at three sizes, fullscreen and a reset, sound after E13

Fifth integration engineer. Merges: `92bcd757` (`ember/determinism-2` db9a0c37: the camera in the Peers hash, display words
masked only), `2dc48db5` and `81c4de4d` (`ember/game` 8771e013, e933625e: E13 sound handles incl. projectiles, the Match
director's tallies in the coverage line); library `sfxt/lib` moved to c7e5e321c (the room's end kept for the shell: left,
removed, closed; 2fabae415 the training call pieces). Every build green on the laptop (94 tests; `SfxtLookFit` and
`SfxtLabStateDump` each timed out once under load at 15 s and passed alone in about 1 s). `check_addresses.py`: Steam
187 of 187 (11 absent), Community 197 of 197 on every merge.

New tools (laptop `~/sf4/scratch/sfxt/int`, copies in `D:\sf4-build\sfxt-int-scripts`): `shell-drive.py` (one virtual
keyboard and mouse under `display.lock`, each copy on its own workspace, the focus taken back from any copy another lane
starts meanwhile, grabs through `grab.txt`, the pointer mapped onto a letter- or pillarboxed picture), `shell-room.sh` (a
dev room at a size with both Readies held), `menu-solo.sh` (one copy alone, windowed or `FULL=1`), `editor-kick2.sh` (the
kick while the guest is in the colour editor, then the editor left with `press.txt` Back), `queue-sound.sh`,
`queue-cov.sh`. `tools/sound-pair.py` matches each battle's sound-bank sheets first (two copies number them apart from the
second battle on) and classes every sound started more often on one copy: predicted, cut inside a rollback window, or a
defect (a restart, a missing sound).

### Item by item

| Item | Verdict | Evidence |
|---|---|---|
| 1. Rebuild, tests, addresses, delay-0 pair | done | the inherited tip and every merge built green; the delay-0 pairs below |
| Camera in the Peers hash (determinism-2) | **every checkpoint equal with the camera hashed** | m1-wvp-d0 (Windows v Proton, MSR All floors, standard v tags) 551/551; m2-aspect-d0 (1024x768 4:3 v 1280x720 16:9, corner v supers) 551/551; a floor change in every match on both copies, rollbacks up to depth 7-8, shown frame never went back |
| 2a. The shell at 1280x720, 1600x900, 1920x1080 | **fits and works at all three** | room with team seats, picker board, team page (cut-out costume picture, the ten colour chips of Custom 1), stage cards, the Floor choices with All floors first, Home, Online play, Settings tabs; the mouse's hit targets (Team and stage, Back, a member's menu, Settings) at 720 and 1080; `notes\sfxt\netplay-shots\shell-sizes` (README there) |
| 2b. Fullscreen | **true fullscreen** | `FullScreen=ON` 1920x1080 on the laptop: device "full screen", Hyprland fullscreen state 2, 1920x1080. The determinism lane's tiled 1892x940 is the compositor's handling of a window that did not ask for fullscreen before it was mapped; SFxT Ember never touches window styles |
| 2c. Resolution change with Ember up | **survives the device reset** | the game's Graphics Settings 1920x1080 -> 1440x1080 with the shell hidden: "overlay: device reset to 1440x1080 full screen: 0x0"; F10 opens the shell with fonts, pictures and the player card; Proton pillarboxes the 4:3 mode and the pointer lands where it is drawn (Back clicked) |
| 2d. The colour editor at 1600x900, left after a kick | **works; the removal notice fixed in the library** | e1-editor-kick-1600: the editor drawn at 1600x900; kicked inside it; Back through `press.txt` leaves it, Ember's Home shows. The News line said "You left the room." (the runtime had "You were removed from the room."): `ApplicationShell::UpdateRoomTransitions` said left_room on every Joined -> Idle. Library c7e5e321c (`RoomEnd`): e2-editor-kick-1600 on it says "You were removed from the room." (`e2-editor-kick-1600-b-notice-2s.png`) |
| 2e. Fight chat | **was not wired; wired and proven** | see "Fight chat" |
| 3. Merges | determinism-2, game (twice) | above |
| 4. Coverage of character events | **partly**: tallies read, names missing | see "Coverage" |
| 5. Sound after E13 | **0 defects in u1 and fireballs; one restart in k5** | see "Sound" |

### Fight chat

SFxT passed an empty `FightChatSeat` to the shell, so neither the feed nor the message box could ever show. Wired
(4a4c50ce, abf23bc2, 03f87125): `src/ember/SfxtFightChat` says where the fight is, takes the window's keys first through
the overlay's generic `takesMessage`/`holdsKeys`/`released` hooks, samples the pad's chord, holds the menu pads while the
box is open, and takes the chord's directions out of the fight's local input (`NetplayBattle::SetLocalHold`), as SFV Ember
holds them. Also drawn: a fight's netplay notice line (stall, unstable link, countdown, hard notices) with no strip.

| Check | Result | Evidence |
|---|---|---|
| Box opens over a fight | yes at 720, 900 and 1080 | `s1600-a-23-box-open.png`, `s1080-a-24-typed.png` |
| A typed message reaches the other copy mid-fight | yes | c2-chat: "player1 hello from player one" in B's feed (`c2-b-01.png`) |
| Quick lines F1, F2 | arrive ("GG", "One more?") | `s1600-b-30-feed.png`, `s1080-b-30-feed.png` |
| Keys reach the game with the box closed, none with it open | yes | s1080, copy A with no bot and its GGPO input record (`SFXT_LAB_FRAMES=1`): pad words 0008, 0001, 0240, 0810 in frames 1434-1781 (keys typed, box closed); 0000 in every frame of the same keys typed with the box open |
| Esc closes and keeps the draft, Enter reopens it | yes | `s1600-a-26-esc-closed.png`, `s1600-a-27-draft-back.png` |
| Mute | a muted member's room lines are not shown; unmute shows the next ones | c1-chat (`c1-b-15-menu-muted.png` "Unmute member", `c1-b-14-after-line.png`, `c1-b-17-unmuted.png`) |
| Silencing, warnings, rate notices | not exercised | they need the bridge's moderation; a burst of Enters is queued one message at a time |
| Frame time | no cost | 900-frame windows p50 16.7, p99 17.7 ms with the box open; the overlay part 0.1-1.2 ms |
| Pad chord (View + direction) | sends its quick lines | a virtual Xbox 360 pad through uinput (`pad-drive.py`, connected before the match): View+Up "GG", View+Right "One more?" in the other copy's feed mid-fight (c4-chord, `c4-b-03-chord-up.png`, `c4-b-04-chord-right.png`); the same pad drives the shell (Down, A, B; pad glyphs in the hint bar). The chord's hold on the fight's directions is not shown: the virtual pad is not the game's player-1 device on the rig (A's input record stays 0000), so nothing could leak or be held |

Every chat pair's checkpoints equal (c1 139/139, s1600 139/139, s1080 151/151, c2 166/166).

### Sound under rollback after E13 (`tools/sound-pair.py`, delay 0, 2 matches each, every checkpoint equal)

| Set | Build | Setup | Real starts A/B per battle | Predicted | Cut inside a rollback window | Defects |
|---|---|---|---|---|---|---|
| s1-u1-d0 | 2dc48db5 | UWZ, Ryu/Ken v Guile/Sagat, standard v supers | 734/734, 530/530 | 0 | 0 | 0 |
| s2-k5-d0 | 2dc48db5 | HFP all floors, pandora v standard | 1452/1452, 698/698 | 0 | 0 | 0 |
| t1-u1-d0 | 81c4de4d | as s1 | 691/691, 522/522 | 0 | 0 | 0 |
| t2-k5-d0 | 81c4de4d | as s2 | 667/667, 632/635 | 1 | 1 (frame 4584, a voice the game cut at 4586) | **1**: B battle 2 frame 5430 cat 6 sheet 11 cue 0, restarted at 5432 after a depth-3 replay (sent to the lab) |
| t3-fireballs-d0 | 81c4de4d | UWZ, Ryu/Yoshimitsu v Guile/Vega, fireballs v pandora | 1207/1207, 571/570 | 1 | 0 | 0 |

The same tool on Part 8's runs reads u1-d0's four restarts and k5's restart and two cue -2 sounds as defects.

### Coverage (the Match director's tallies in room matches)

| Set | Setup | Matches | How rounds ended | Floor changes | Named tallies | Checkpoints |
|---|---|---|---|---|---|---|
| v1-tags-assault | HFP, tags v assault | 2-0, 2-0 | KO | 1, 2 | PandoraStart 2, Reversal 2-5, Counter 1-7, recoveries 1-5 | 552/552 |
| v2-supers-crossarts | JUR, supers v crossarts | 2 | KO | 1, 1 | as v1 | 544/544 |
| v3-throws-timeover | MSR 3x30, throws v fireballs | 0-2, 1-2 | battle 1 by time over (Finish and RoundResultDemo, no KO signal), battle 2 one KO | 1, 1 | Reversal 5-11, Counter 4-8 | 498/498 |

Tags, Cross Assault, supers or Cross Arts and throws have no name in the tallies or the per-event keys ("attack 0x2",
"attack 0x20", "attack 0x40" are unnamed kinds): sent to the lab. Until they are named, only Pandora, time-overs and floor
changes are counted.

### Also in this part

- The units Arcade board of a team room at 1600x900 and 1920x1080 (no input; `u-arcade-*`): fits.
- v4-pandora-tags (UWZ, pandora v tags, delay 0, 2 matches): 854/854.
- `ember/determinism-2` 9587a522 merged (1092a7a8: its log and section 8, the reduced cross-machine pass); its tools'
  `sound-pair.py` was already this line's. EMBER_DETERMINISM.md and EMBER_VERSUS_RE.md now say what the code does with
  Setting +0xC0/+0xC4: each machine's own, read only by the HUD's bar placement.
- A thermo-nuclear review (subagent) of this part's fight chat commits: the overlay no longer knows fight chat (generic
  hooks), the chord's hold moved from every menu pad entry to the fight's local input directions, `sound-pair.py`'s
  sheet pairing needs votes and a permutation; the notice line keeps a local copy of SFV's rule because SF4's
  `overlay::MatchStripOf` is in SF4's own target (a shared library function would serve all three: for main).
- The SF4 targeted set for library c7e5e321c: not run here (the laptop's `ci/cross` patches are stale for this source;
  the training engineer's tree runs it).
- The thermo-nuclear review of the whole SFxT diff (`80862fa8..HEAD`, four reviewers by area; no source file over 1,000
  lines) ran ahead of the final pass. Fixed here (1d45390d): `build.ps1 -Lab` states `SFXT_LAB` on every configure and the
  receipt records it (a lab tree could make a player-looking build); the Random note is sent only when it changes; an
  unreadable save's colours are logged once; stale comments. Routed by the coordinator: the sidecar/xlive, shell and tools
  findings to `ember/review` (among them xlive's `XUserGetName` reading `ember-settings.json`, which nothing writes since
  the library's settings store took over, and `Exit()` from a non-game thread), the core and lab findings to the lab,
  a shared notice-line helper to the library.

### Later the same night: training merged, the sound fix, double KOs, Training's keys

Merges: `ember/game` 5b9345f3 (f5a685d8: a real sound no stub claims is parked for three syncs, so a second rollback
that brings its stub back retakes it; 7bdc7ac7 launch-carried gems; E15: a double KO's scene request no longer leaves
every later load across a scene change failing; the coverage line split, each round's end kind) and `ember/training`
5ee6d149 with library `sfxt/lib` 7703bb908 in one build (f3a6ef6d: 97 tests, addresses Steam 223/223 with 11 absent,
Community 233/233). Conflicts: `SfxtShell.cxx` keeps training's go-now pad, the lab controls' hold and F10 with this
line's fight chat (one pad read per update); `VersusLaunch.hxx` takes training's (the Setting layout is `game/Setting.hxx`,
the launch types `RequestFill.hxx`, where the gems went); `SfxtLookCache.cxx` this line's. Then `ember/game` f3aa0ff5
(8a159d22: two of the review's core findings).

| Run | Result |
|---|---|
| w1-trwait (wait in Training, `int-tr-wait.sh`) | A waits in a room's Training (room line, frame meter), B's seat is the call, A comes back, the match plays: 139/139, Setting diff 0 values (24 pointer words) |
| t2-trkeys (F10 in a room's Training, input) | "training: back to the room (F10)", the shell on the room with Wait in Training offered again (`training-int\t2-a-02-after-f10.png`) |
| t3-gonow (Enter during the call's countdown, input) | "shell: go now on the Training call (Enter)", the leave asked at once |
| z1-u1-d0 / z2-k5-d0 / z3-fireballs-d0 (sound) | 540/540, 701/701, 633/633; defects 0, 0, 0 (one predicted-frame sound in z1); every battle's tally "0 parked, 0 started twice for one stub", as the tool counts; t2's restart at 5430 is gone |
| z4-mirror-d0, z5-mirror-same (MSR, Ryu/Ken both sides, `mirror` bot) | 748/748, 663/663, but **no double KO** in netplay (side 1 won every round; round end kinds 1 and 10): E15 is proven in the synctest only until a launch that forces one |

### Morning: a battle held forever, the double KO in netplay, the coverage readers, the review merged

**Defect found by Kate (a frozen held battle), fixed.** The desktop copy of a Windows v Proton pair sat in a held battle
(camera in the stage, empty bars, "Remaining 0/1": the first frame's HUD before the round is set up) for ten minutes. Its
peer, the laptop host, had been stopped by the harness while the guest's battle loaded (the host's dev room gave up
waiting for a guest that was queued behind the desktop's three other SFxT copies; `sfxt-wvp.sh` now waits for a desktop
slot before it starts the host). The guest heard "Match session failed: gameplay_peer_closed phase=4" and the room closed,
but the library's teardown (`CancelLocalMatch`) aborts only a live session (`Battle::Live`) and `DropNextBattle` only an
armed launch, so `NetplayBattle` stayed Loaded. Fix (f6aacd7e, 4bf6ca08): `RoomBattle::Poll` calls
`NetplayBattle::MatchGone()` whenever `facade::IsRuntimeMatchLive()` is false (the match session's own Live, as SFV Ember's
RoomBattle asks before its session; `session.match` stays Preparing after the failure, so that test did not fire); a
battle waiting for its session (Loaded, Synchronizing) leaves (Aborted). Unit test `ABattleHeldForAMatchThatIsGoneLeaves`.
Proof, laptop only: k3-kill-load (copy B killed at its "battle bound"): A left and the shell came back over the room about
4 s after the failure, which the library's gameplay-peer timeout reports about 34 s after the kill; k4-kill-fight (B
killed 10 s into the fight): "Opponent disconnected", the shell back with "This table's game was cancelled". SF4 and SFV
Ember (read only): SF4's Live is true from GGPO's start, before its hold, so Abort reaches a held battle; SFV's held battle
asks IsRuntimeMatchLive every frame. Neither shares the freeze; a library-level `MatchGone` adapter call from
`CancelLocalMatch` is optional hardening for Kate to decide.

**E15 proven in netplay.** `ember/game` e351c1a1 keys the netplay bot's pad by the session frame, so a mirrored pair stays
a mirror: z6-mirror-dko (Ryu/Ken both sides, `mirror,7` on both, MSR, delay 0, 2 matches): two double KOs in every match
(RoundDoubleKODemo, round-end kind 2) and the match goes on through the next round to its result (a draw), 799 and 1,426
rollbacks, every checkpoint equal (662/662).

**Coverage on the split line (x1-x4, delay 0, 2 matches, every checkpoint equal).** Named in the logs: Cross Assault (x1:
AssaultStart 1, assault entry starter 1 and partner 1), Pandora (PandoraStart 3 in x2, 2 in x4), time-overs (round-end kind
10: 3 in x2, 4 in x3, 2 in x4), KOs (kind 1), floor changes, Reversal, Counter, recoveries, gauge bars; move kinds as hex
masks. Tags read "tag-in kind 0" (the lab's tag reader is known wrong) and Cross Art is not counted (the bot's Cross Art
ignores facing): both with the lab. x1 725/725, x2 948/948, x3 511/511, x4 757/757.

**`ember/review` merged (be7b7598).** Conflicts with training resolved: EmberHost ticks Training, then the sidecar layer's
`afterTick` (the dev room); the ExitProcess hook goes through HookSet beside the frame meter's and the training host's
installs; the pick store keeps Training's dummy in the settings overlay's `sfxtPicks`; `DevTraining` joins the dev room in
the lab build; the frame meter takes `RunningExe`; DEV_SWITCHES lists Training's switches as lab. Two test fixes after it
(Training's test links the log stub; its round trip parses its JSON). Build 103/103; addresses Steam 237/237 (80 absent by
design), Community 316/316.

### Day: the desktop's 5 s stall, the helper at the sidecar's start, pictures off the frame

**The lab's 5 s stall on the desktop (07:03, lab build, data-3 and data-4) was a starved machine, not one of our parts.**
The 9,466 ms frame was the runtime's start frame ("present 7,608", "overlay 1,855"): the costume pass had not begun (its
"155 of 155 to take" is the next frame's). In that window everything ran 30-100x slower than normal (the art read 2,210 ms
against 4-25 ms; picture decoding 1,602 ms against 47-120 ms), the game's own frames had stalled 5-18 s just before, the
two copies' long-frame lines were identical to 0.1 ms and their hang samples (strlen inside a vsprintf) fell at the same
instant, and all three lab copies' fingerprints finished at the same 12:03:42.3. The lab rig has no sf4-net.exe (error 2).
What could still hold the game thread on a slow PC was moved off it anyway:
- e0cadb2c: the present part is split, so a long frame or a hang names the costume pass ("costumes"), Ember's start
  ("start") or the rest; the runtime's start logs its game-thread time.
- bac2413f: the look folder's opening (stamp, emptying ~465 files for another game data, the sweep and the listing) is the
  folder writer's first job, not the game thread's.
- e0342750, bdaa772b: the picture store decoded on the game thread under a budget counted in units (8 a frame), which a
  busy PC turned into 160-305 ms frames, ten in a row. A time budget alone would not do: one stage picture is four faces'
  work, about 40-55 ms on that desktop (908.7 ms for 66 pictures). The store now has a decoder thread (`JobThread`, the
  folder writer's queue made a class both use) that reads the game's art first and then decodes each picture asked for;
  a frame makes the decoded pictures' textures within 4 ms (at least one).

**f1-one-beside-lab (desktop, 07:58, bac2413f, one empty-cache copy beside the lab's two running copies):** the pass took
all 155 looks in 540 s, none given up, no hang line; a look cost at most 27 ms of the game's frames (the cut-out's
readbacks); the folder opened by the writer in 16 ms; the worst frames were the runtime's start (257 ms, "start 246.7": the
library's `StartHelper` on a fresh settings folder, once per install, left as it is) and the picture decoding before
e0342750 (overlay frames of 41-161 ms, "decoding 908.7 ms in all, 160.4 ms in the busiest frame").

**The helper starts at the sidecar's start (69dd74a3, bdaa772b).** sf4-net.exe was started only once the main menu was
up and the fingerprint read; under Proton on a busy laptop its start took up to 55 s with no word to the player. It is now
asked for in DllMain once the hooks went in (`StartEmberHelper`), on a thread of its own, as SF4 Ember's launcher starts
it beside the game; until the runtime runs the main menu shows the library's new `runtime.ember_starting` ("Ember is
starting…", all 14 catalogs, library d4f81ac1a; SF4 and SFV never show it). h2 (laptop, 07:58, four copies booted at once,
Wine `+process` trace): CreateProcess 70-94 ms, the thread began 61-81 ms after the sidecar's start, the main menu waited
26-32 ms, the runtime's start took 4-16 ms; both pairs PASS (145/145, 151/151). Desktop f1: 953 ms, the menu waited 16 ms.
At load ~4-7 the old 55 s case did not come back; it was only ever seen at load ~15.

**After the reboot (laptop on the RTX 3060 again; the h3 copies before it ran on the AMD iGPU fallback, so only their
helper and CreateProcess times count).** h3 (rig pair, load 31.7 from SF4's hotfix build): CreateProcess 97 and 129 ms,
the main menu waited 52 and 47 ms. F10 (bac2413f, a real key under the display lock): "dev room: waiting in Training for
an opponent", then "training: back to the room (F10)" and the battle left for the main menu. Go now on 9cf2161c (Enter
now through the shell's `takesMessage` with the whole message, b37be52a): one "shell: go now on the Training call
(Enter)" for the press (no repeats counted), the battle left, match 1 of 1 played, checkpoints 145/145, Setting diff 0
value differences.

**f2-decoder (desktop, 86d09c05, two empty-cache copies beside a lab copy, while the copies' 40 MB folders were still
being scanned):** pictures "66 ready over 12 frames; decoding 1,992 ms on the decoder's thread; textures 1.5 ms in all,
0.5 ms in the busiest frame" (c2 alike). Two other first-start costs showed: the main menu's first notice parsed the
library's 14 text catalogs on the game thread (overlay 3,996 and 3,626 ms in the frame before the runtime) and the
runtime's start took 2.8 and 2.4 s (the library's `StartHelper` on a busy disk); c2 had one hang line in the shell's
first draw (2.8 s). 9cf2161c reads the catalogs on a thread of their own at the sidecar's start, and the notice waits for
them. **f3-text (desktop, 9cf2161c, the same setup):** the catalogs read in 31 ms off the game thread; both copies took
all 155 looks in 395 s, none given up, no hang line; the textures' busiest frame 0.6-0.9 ms; no frame over 20 ms in the
costume pass's part; the only long frames of Ember's were the runtime's start (262 and 296 ms, once per install) and
one overlay frame of 68 ms as the pass ended; the rest were the game's own loads (up to 93 ms).

**The lab's tip merged (99a59b1a, `ember/game` e38f3a98: R2 green at every depth, one seed writer, one sound-stub list,
the K.O. banner follower removed).** Clean merge; build 104/104; addresses Steam 237/237 (80 absent), Community 316/316.
y4-d0-lab (laptop pair, delay 0, All floors on MSR, 2 matches): 315/315 equal, the seed-base lines alike on both copies
(68bd9175, 33ab0154). w4-lab (Windows v Proton, delay 0, All floors on JUR, 2 matches of 3/99): 892/892 equal, seed bases
alike (6cfdd238, 39e20dcd); `tools/sound-pair.py` on it: 0 defects (1,825 and 1,116 starts, none more on either side).

**The attack entries' hit counts, and the reduced cross-machine Peers pass (a0ae523d).** The fighter's and the
projectile's 0x54-byte attack entries were masked from +0x3C to their end, which hid their hit count (+0x4C) and
pending-hit flag (+0x50) from the synctest and the checkpoints; the mask now covers only the embedded collision's four
heap words (HashMasks `kBoxCollision`, a test pins it). Desktop synctests on it: N=8 (MSR, supers, 3 battles) 10,973
compared, 0 mismatches; random depths with mispredicts (JUR, fireballs) 14,061 compared, 0 mismatches. The Peers pass
of EMBER_DETERMINISM.md section 8, det tree built from a0ae523d (library 7703bb908), every pair RESULT EQUAL (peers,
stream, clock, ignored), every log's seed audit "the table and the scan agree":

| set | bot | same (2 desktop) | camcross (desktop v laptop fullscreen) | camaspect (laptop 4:3 v desktop 16:9) |
|---|---|---|---|---|
| msr | corner | 11,811 (rerun: the first try's copy B took the select screens' picks) | 11,662 | 11,745 |
| msr | pandora | - | 12,506 | 12,336 |
| msr | supers | 9,771 | 9,810 | 9,665 |
| projectiles | supers | 9,424 | 9,372 | 9,400 |
| msr | tags | 15,502 | 15,349 | 15,405 |
| guests | supers | 8,258 | 8,152 | - |
| tekken2 | supers | 8,759 | 8,847 | - |

Two laptop copies (one unfocused), three each: items 8,955 / 9,068 / 9,098, tekken 5,177 / 5,198 / 5,251, floors
9,322 / 9,328 / 9,380. Every run held 54.9-60.2 fps. The section 8 ctest line needs `WINEPATH` naming the det build's
vcpkg bin (30 GGPO and battle tests fail to load their DLLs without it; all 104 pass with it).

**ember/training-2, ember/ranks merged; the beta package.** training-2 (8b9cdb3d): one Training battle object, one fill
path for Versus and Training, a PickScreen per whose-pick, input layers; build 106/106, the wait-in-Training pair PASS
(Setting diff 0) and Training from Home with the meter. ember/playtest merged and finished: version 0.1.0-beta.1 (SFV
Ember's scheme), `scripts/package.ps1` run from a player build, a package-only boot on the laptop (first-start welcome
over the main menu, the helper in 74 ms). `notes\sfxt\PUBLISH.md` is the hand-off.

**ember/launcher merged, then the lab's holder rule (ad52c1d4).** The launcher (with ranks and training-2): build
39e1643d 107/107, addresses Community 317/317 and Steam 238/238. The lab's merge (3ff3cf29) failed two script tests:
HashMasks.cxx's new `ActionHolders(attackVector)` (the attack, hit and body vectors at +0, +0x20C, +0x364) was unknown
to the coverage reader; `tools/coverage/declared.py` now evaluates it from the function's own body (a test pins the
offsets) and the table's vector lists were rebuilt (order only; the masks and section 4's tables unchanged). On 3fb54851
(library c9033c8ab): 107/107, addresses Community 317/317 and Steam 238/238 (80 absent).
- w6-holders (Windows v Proton: the desktop int rig v the laptop's rig2, delay 0, 2 matches of 3/99 on JUR All floors,
  Guile & Ryu v Ken & Ibuki for the projectiles): 316 + 549 = 865/865 equal; seed bases alike (45aa0964, 953de65b);
  the second battle's 1,946 rollbacks left live effects differing in 0. (Its first try stopped at "other_build": the
  desktop rig's install had not run, Git Bash having turned its `/home/...` argument into a Windows path. The install
  also copies the laptop rig's settings, which have no answer to the launcher's save question, and this PC's Documents
  hold a save: `sfxt-int-run.ps1 install` now writes the rig's "fresh" answer after the copy.)
- y5-d0 (laptop pair, delay 0, 2 matches): 256/256 equal. trw4 (wait in Training): the call's count, the battle told to
  leave, the match; Setting diff 0 values.
- The pause menu during a call: the library's `CallFollower` holds the count's last frame until the battle steps, so a
  held pause menu holds the call; the room's Ready timeout is the room authority's own (90 s, `RoomModelTimers.cxx`) and
  unqueues the member whatever the client shows. Read in the code, not run (a virtual pad's Start reaches every Proton
  copy on the laptop, and other lanes' copies were running).
- The package from 3fb54851 as a new player (no save, no settings, the game's defaults: fullscreen): fast boot answered
  the game's first-start notices, the main menu took input after 31 s, the helper started in 83-98 ms, Ember's welcome
  (step 1 of 2) in front (`notes\sfxt\netplay-shots\package\pkg-fresh-welcome.png`). The rig's window shot is black
  for a fullscreen copy: `pkg-boot.sh` now also shoots each output.

**Vector contents between machines (`ember/game` 82fca635, docs 933bd16e).** The mementos' vectors are now hashed in
both scopes (heap-pointer vectors count only their length between peers), so the checkpoints two machines compare
cover them. HashMasks.cxx now declares vectors as `Run(first, {Holds...})`, `UnseenRun<N>(first)` and a single
`HashedVector{offset}`; the coverage reader evaluates them to the same memento offsets (5e6b4068), and the table needed no
rebuild. On 5e6b4068 (library c9033c8ab): 107/107, addresses Community 317/317 and Steam 238/238 (80 absent).
- w7-peers (Windows v Proton, the w6 setup: delay 0, Guile & Ryu v Ken & Ibuki, JUR All floors, 2 matches of 3/99):
  316 + 549 = 865/865 equal, seed bases alike (30f9c866, e37e2b2a).
- y6-d0 (laptop pair, delay 0, 2 matches): 256/256 equal. y7-d2 (laptop pair, delay 2, the same picks): 128 + 134 =
  262/262 equal, rollbacks up to 7 deep (98 and 123 rollbacks, 284 and 462 frames replayed).

**The player path from the package alone (laptop, two new players).** Two copies unzipped from the package into
folders of their own, each on its own game copy and Proton prefix, with no developer switch but SFXT_REPORTS=0 (each
copy's data in its prefix's own %APPDATA%\sfxt, as a player's), driven by keys and mouse under the display lock
(`shell-drive.py`; `pp.sh` sets the rig up). The first try (3b0b7a62) found a defect: both new players were "Player",
and the second to join was refused ("That player name is already in the room. Change it in Settings."; its pasted
invitation cleared). f7a4eeb6 and 5bebf433 give a player with no saved name "Player-" and four random digits at the
first start, saved once as their displayName (written at once through the store's merge; queuing it started the
settings writer's thread from the first ask, and a process that never stops the writer, the sidecar instance test in
a player build, then hung at exit). On the 5bebf433 package: A Player-7944, B Player-4181. A: the welcome (speech, then
language), Home, Online play, Create room (1 round of 30 s), Invite, Copy invitation (the clipboard held all 237 bytes,
`sf4e3:...`). B: the welcome, Join room, Paste invitation, Join. Both took a team in the picker (Kazuya & Nina;
Guile & Chun-Li), sat at table 1 and pressed Ready; one match (a time-out draw, 0-0), both back in the room offered
the rematch; B left (A's chat: "Player-4181 left the room"), then A. Checkpoints 114/114 equal, no crash or hang line.
A started again kept Player-7944. Shots and both logs: `notes\sfxt\netplay-shots\package\player-path`.
- "Copy invitation" is not empty: the copy put the whole invitation on the clipboard every time. The empty clipboard
  first seen was the laptop's own: `~/.local/bin/clip-bridge.sh`, a RustDesk helper that bridges the Wayland and X
  clipboards with `wl-copy` and `xclip` (Xwayland already bridges them), blanked every value, a plain `xclip` one
  included. It was paused for the run and started again as Hyprland's exec-once starts it.
- Online play lists Public rooms and Create room offers a Public visibility; the library has no switch for a game to
  leave them out, so BETA_NOTES and the README say plainly that public rooms are not open yet for SFxT.
- A copy's fullscreen mode is rebuilt each time its window is shown (a few seconds of a squeezed picture under
  Proton); a drive waits for it before a click.

### State and next steps, in order

State: `ember/integration` at the commit that adds this text: the package (0.1.0-beta.1) is built from 5bebf433, the
commit before it (this one adds only this text); `notes\sfxt\PUBLISH.md` names its commit, library and hash.

1. The beta group's first session: a Windows run with a second person (the player path ran on the laptop).
2. Not run: the chord's hold on the fight's directions on a real pad, a held pause menu during a call (read in the code
   above), silencing and warnings (the bridge's moderation), the match strip (a design choice), public rooms and ranks
   (the bridge deploy, Kate's).
