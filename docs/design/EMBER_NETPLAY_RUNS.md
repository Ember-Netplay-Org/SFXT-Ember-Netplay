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
stage's own Lua effects, which the audit cannot see. W5_CONTROL_PLACEHOLDER
