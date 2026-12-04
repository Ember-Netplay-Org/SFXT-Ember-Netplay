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

### State and next steps, in order (part 7's handover)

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
