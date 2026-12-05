# The rollback core's first in-game session: what to run and what to look for

Status: 2026-12-03, written by package B4/C5 for the in-game lab (package C3's lab half). Everything below EMBER_ROLLBACK_CORE.md
rung R2 has passed without the game (`SfxtBattleGameBattle`, `SfxtBattleSession`, the game and netplay tests: 28 of 28
under Wine on the laptop). Nothing here has run in SFTK.exe yet. Run the steps in this order; each one assumes the ones
before it passed. Laptop rules: guard lock first (`~/ai/ram-lock run "<why>" -- <cmd>`), `~/ai/model-mode.sh off` for
the display and `on` after, the Community exe, no debug registers (R61).

## 0. Wiring the lab driver

The composition the lab builds once per process, in this order (one `HookSet`, committed once, after the port base's):

```cpp
const game::BattleAddresses& a = *game::BattleAddressesFor(build);       // build from game::Detect(MainImage())
game::InstallBattleDriver(hooks, a);
pads.InstallInto(hooks, a);              // game::PadIo
sound.InstallInto(hooks, a);             // game::BattleSound; sound.SetLog(sink, true) for the sound: lines
hud.InstallInto(hooks, a);               // game::HudUndo (the HUD's two undos, ROLLBACK_CORE 4.8)
effects.InstallInto(hooks, a);           // game::BattleEffects
const bool camera = patches.InstallInto(hooks, a);   // game::BattlePatches; false: log "R25 site not found"
const game::HookResult hooked = hooks.Commit();      // log hooked.status and hooked.hook on failure
game::GameEngineCalls engine(a);
battle::GameBattle game(a, {engine, pads, sound, hud, effects, patches}, log, game::MainImage());
game::SetBattleDriver(&labDriver);
```

`labDriver.Update(update)`: on the first update of the lab Versus battle `game.Bind(update.System(), seed, &why)` (log
`why` on false), then make `netplay::SyncTester tester(game, config)`; every update `tester.Step(LabBot inputs)`, then
`game.AfterFrame()`, and return `game.LastUpdateResult()`. `BattleGone(system)`: `game.Unbind()`. Give the game a
`StepClock` that sums each `BattleStep`'s milliseconds and logs the medians every 600 frames (X12). Expected at once:
`game: battle bound, seed ...`; no `game: netplay refused` and no `effects: no pool snapshot` line. At the end:
`game: battle over: ... camera patch on, items zeroed N, save held|not held, seed written` and the `effects:` line.

## 1. X1, the frame key (EMBER_ROLLBACK_CORE.md 2.2, last paragraph): synctest N = 1, one round with supers

The lab adds these lines (they are not in the core): `x1: clock F before B after A` per update (A - B is 1 in a running
substep, 0 when paused; anything else is a finding); `x1: save F key {lo,hi} vfx N stamped-after K` per save (K = live
Vfx objects in every container's list +0x87C with spawn id (slot 13) above hi; 0 expected in Fight); `x1: restore F
killed K kept M` around the restore; after each restore no live Vfx object with a spawn id above hi (dangling: 0 or the
run fails). Also expected: the first save's ring check passes (no `game: ... memento ring` failure), `MementosHold`
never fails inside Fight, no `a restore met no sound Actor` line, and after each RoundStart the clock reads 0.
Log control words [8] and [9] (System +0x54) once per battle (X8: one substep per update).

## 2. The hashing discovery run (X6, `lab/CoverageAudit.hxx` "HOW TO RUN IT")

Three battles (Ryu/Ken with fireballs and supers; Cole or Pac-Man; a guest and Vega or Cody), `DiscoverChangingWords`
once early in a round and once after a hit spark, `coverage:` lines turned into Both groups in `HashMasks.cxx`. Commit
the masks before step 3, or the synctest reports the memento's own-buffer pointers as mismatches.

## 3. The synctest proper (rung R2)

N = 1 on Ryu/Ken, then N = 1..8 with a schedule seed, then N = 8 mispredict, each over 3 rounds. Expected: no
`MISMATCH`. On one, the report names the parts that differ (`Chara::Detail::Actor #0`, `E1 input window #0`, ...):
the first named part is where to look, a gap region by its row of the gap list, a memento by its class. Watch the
StepClock medians: save <= 0.15 ms, load <= 0.25 ms, no frame over 12 ms at N = 8.

## 4. The effects (EMBER_EFFECTS_ROLLBACK.md 5.4 and 9.5), in this order

1. Experiment 1 (threads on `EmEffect` vf5/vf6/vf10/vf12, `ParticleVisualComponent::vf4`) and 2 (no DecorFx factory call
   after the first FIGHT; the core's guard says `effects: a stage effect was made or freed inside a frame` if one comes).
2. Experiment 3 with the effects off (a lab switch that skips `BattleEffects::BeginBattle`'s open): the bug's baseline.
3. Experiments 5, 6, 7 with the pools on at depth 7: consistency after every restore (dangling 0, orphans 0), no outside
   pointers in the saved slots, equal pool hashes at depth 0 and 7.
4. Experiments 3 and 4 again: `ticks == vfx` for every Ecb, `eva: decor net steps/frame 1.00`.
5. Experiment 8 (two copies, visual) belongs to rung R3, after package A3.
The battle's `effects:` end line must show `held 0 reclaim-overflow 0` between battles and no corrupt or over-budget count.

## 5. Sound and HUD, live

- Sound (C1): `sound:` lines on (`SetLog(sink, true)`); across a rollback over a KO the "K.O." call is heard once (the
  outside-call dedupe), no real sound starts on a replayed frame, a voice found late starts that far into its cue (CRI
  start time, Community only), and the `sound: measure` lines are within 5 points of the offline baseline.
- HUD (C2): the tag-cancel variant of the bot; the life bars follow every tag across rollbacks (no bars stuck on the
  wrong fighter), and a cockpit of a later offline battle is never read (SFXT-15).

## 6. Patches and the result

- R25: `camera patch on` in the end line; the bytes revert after the battle (an offline battle after it keeps the clamp).
- R22: `items zeroed N` above 0 in a Cody or Vega battle.
- R19: `seed written`. If it reads `not written`, MatchStart ran before `Bind`: call `BeginNetplayBattle` at arm time
  (package A3) and run again; until then the two machines' fighter seeds differ.
- R39: in a full match, `save held` and the game's save starting after `game: result final at frame N` (the lab calls
  `game.TakeConfirmedResult(tester.Frame() - 1)` after each step: in one process every input is confirmed).

Report each step's numbers in `notes/sfxt/STATUS.md` and the open questions answered in EMBER_ROLLBACK_CORE.md section 9.

## Results (the running log: date, commit, run, numbers)

All runs on the laptop, Community exe (`fix12` v1.2), one copy, `~/sf4/bin/sfxt-lab-run.sh` (rig
`~/sf4/scratch/sfxt/lab`, source `laptop-setup/linux/sfxt-lab-run.sh`), lab build `sfxt-lab-build.sh` (tree
`/mnt/games/sfxt-build-game`, `SFXT_LAB=ON`). Logs are kept as `~/sf4/scratch/sfxt/lab/runs/<name>.log`.

### 2026-12-03, 41188fbb..32301b80: boot, first light, discovery

- **Boot (step 0).** `lab: Community exe`, `lab: 22 hooks verified and committed in one transaction` (every prologue and
  slot checked by HookSet), `sidecar loaded: ... battles driven by the rollback core's lab`. No sidecar netcode hook in
  the process (ChooseBattleOwner). `game: battle bound, seed 5eed0000` on the forced Versus' first update.
- **First light (d1-ryu, reference run, Ryu/Guile v Ken/Dhalsim, bot supers):** GameBattle drove a whole match frame by
  frame (save every frame, no restore): three rounds, two round restarts, `game: result final at frame 11607
  (confirmed input 11606): winner side 1, rounds 1-2`. Frame median 1.4 ms (the game's update 1.35 ms), save median
  0.08 ms (mementos 0.065, extras 0.010), two frames over 12 ms (19.6 and 15.4 ms, both inside the game's own update at
  a round's end). X8: `control [8] 1 [9] 1` for the whole battle (one substep per update).
- **Finding: the stage effect guard.** `effects: a stage effect was made or freed inside a frame at 96` (the intro):
  the pools were off for every battle. Fixed in 32301b80 (the guard trips only in frames a load can still reach behind).
- **Finding: X3's timing.** At each round restart the clock goes back (`clock 3433 -> 1`: reset and one substep in the
  same update), but the live key saved just before it is still held by every director's ring (`x1: round restart ...
  STILL HELD`): the rings are not invalidated in that update. Harmless while no load targets a frame that ignores the
  inputs (R34: the many KO and intro frames lie between), but X3's "rings invalidated with the clock" is not exact.
- **Finding (IDA, Steam 0x831140): the update control struct's slow-motion divider is state no save covers.** Every
  update ends with `if (++c[13] > c[14]) c[13] = 0` (System +0x54 words [13] +0x34, [14] +0x38), and the substep runs
  only while `!c[13] || c[11]`: with c[14] > 0 the battle runs one substep every c[14] + 1 updates. E6 saves only
  [5] and [6] (+0x14..+0x1C). [8]..[11] are rewritten to 1, 1, 0, 0 at the end of every update (no carried state);
  [12] (draw skip) and [13] are cleared by a round reset. The setter is DirectorMediator slot 36 (S 0xB5F890:
  `control[14] = n`; slot 37 reads it); slots 38/39 (S 0xB5F730 / 0xB5F640) set, clear and read flag bits in [15]
  (+0x3C). So [13], [14] and [15] are battle state in no memento and no extra. Expected to show as a replay across a
  slow motion (a KO).
- **Discovery (step 2, X6): d1-ryu, d2-ryu (Ryu/Guile v Ken/Dhalsim), d2-items (Cody/Vega v Pac-Man/Cole), d2-tekken
  (Kazuya/Heihachi v Mega Man/Raven), at fight frames 60, 900, 1200 and 2400.** 17 ring classes met in every battle
  (the items' rings never: no item was out at a discovery), 0 unknown rings, 0 unreadable, the same words in every
  battle and at every frame. No word points into the ring's buffer outside its own entry. Own-buffer words: fighter
  +0x1BF8..+0x1C10, +0x21C4..+0x21CC; projectile +0xE4..+0xEC, +0x510; Team +0xC; PostEffect and the Vfx container +0x4;
  AI +0x1A4. Per-record words: every one a heap word each entry owns by its values (std::vector {first, last, end}
  triples: first == last or a few elements on, end at the capacity): 30 triples in the fighter, 22 in the projectile,
  the coordinators' +0x4.., Team +0x64, the projectile manager +0x28, PostEffect +0x14, BlackOut +0x10, and the
  Training director's four std::string buffers. All masked in both scopes (66bb21a8, HashMasks.cxx "THE DISCOVERY
  RUNS"). Gap noted: the contents of the mementos' own vectors are not hashed.
- **Finding: stage effects mid-fight.** Every battle on Training Stage (UWZ/0) trips the guard right after FIGHT
  (frames 889, 947, 956: within the first 70 fight frames): a stage script makes or frees a DecorFx effect inside the
  rollback window, so the pool snapshot is off for those battles. Open (part D): DecorFx actors are in no memento.

### 2026-12-03, e0152b8d..379fc8ea: the synctest at N = 1 (Windows desktop from here: `laptop-setup\windows\sfxt-lab-run.ps1`)

From here the synctest ladder runs on the Windows desktop (native Windows, Community Fix v1.1 exe at `D:\sfxt-test\lab`,
logs `D:\sfxt-test\lab\runs`), pictures on the laptop. Each line says which machine.

- **Desktop, x1-n1 #1: crash in the lab.** The first save's X1 census walked a Vfx container's list with the head read
  from +4 (`a list did not walk`, then an access violation in VfxCensus.cxx). Container slot 14 (S 0x87B720) reads
  the list as {head, size}. Fixed (e0152b8d). The crash also showed a Windows error box: a lab process now turns
  the system's error boxes off and ends itself (exit C0DE0C4A) on an access violation in its own module;
  `SFXT_LAB_CRASH=300` proves it (exit C0DE0C4A, no WerFault, no box). Not seen on the laptop: no census had run there.
- **Desktop, x1-n1 #2/#3: the scene request's layout.** The first load (frame 888, the first fight frame) was refused
  ("heap string"), then a text compare crashed reading "leSt" of "RoundStart" as a pointer. The `flow: request` lines
  read the layout off the game: MSVC 2010's std::string (text +0, size +0x10, capacity +0x14, allocator +0x18);
  requests "RoundStart" (frame 723), "Ready" (738), "Fight" (888). Fixed (b46e9f3b).
- **Desktop, x1-n1 #4: the vectors' allocator words.** RestoreMismatch at 888, depth 1, in all 16 projectiles, bytes
  +0x208 only (the allocator padding of an empty std::vector, which no record writes). Whole vectors masked
  (379fc8ea).
- **Desktop, x1-n1 #5: the Vfx container's padding.** A replay at frame 927 "differed" in Vfx::Impl::Container #3
  +0xC: the record (S 0x87B640) copies the arena to a 16-aligned address inside the entry, +0x10; +0x8..+0x10 is
  padding no record writes. Masked.
- **Desktop and stage: the stage effect guard.** On Training Stage (UWZ/0) the guard trips right after FIGHT on Windows
  too (frame 911), so the pools are off and the effects are re-ticked by every replay. The synctest runs from here use
  ELV/0 (no trip: 62 pool restores, 0 errors in 62 fight frames).
- **OPEN (the next step): a listed Vfx object leaves its container outside the reclaim the hold covers.** Desktop,
  x1-n1 #6..#9 (UWZ and ELV, N = 1, bot supers seed 3): a replay at frames 928..956 (it moves from run to run: see
  below) differs in Vfx::Impl::Container #3's arena +0x12..+0x17 (the first object slice: zero after the first play's
  kill, `2c 00 11 00 02` in the replay). The trace: in the live update the containers' live lists lose one object
  (`vfx 2` -> `vfx 1`), VfxReclaim notes no reclaim (`0 reclaimed through the hold`), and the alive getter answered
  "dead" once **outside** the VfxDelete reclaim (`1 dead objects answered outside a reclaim`). The replay of that update
  after a restore does not remove it again (the object is off the list, so nothing processes it), so its arena slice
  keeps the restored bytes. Ruled out: the pending vector (+0x86C, slot 17 S 0x87D590: empty at every save), slot 13
  (no unlink), slots 15/18 (no unlink), the hook placement (the object's class is Vfx::Impl::Actor, whose slot 15 is
  hooked; VfxDelete calls slot 14 virtually). Next: find the getter's other caller that unlinks (an xref scan of
  `call [reg+3Ch]` near list unlinks in 0x86E000..0x880000, or a one-shot return-address log in AliveShim when it
  answers dead outside a reclaim: the lab has the hook), then either hold that path too (VfxReclaim) or let the replay
  repeat its kill (VfxReclaim's owed kills, 9fce7a03: built for the reclaim path, never triggered yet: `kills repeated 0`).
- **The mismatch frame moves between runs of the same seed** (928, 929, 931, 950, 951, 956 across builds and stages;
  the same build and stage twice: 950 and 951). Same bot, same seed, same first fight frame (888): something in the
  battle is not a function of the inputs across processes (an effect lifetime in real time, a pool's free order, or the
  object census itself). The synctest compares within one process and is unaffected; the two-copy rung (R3) is not.
  To measure: two reference runs (N = 0) with SFXT_LAB_VFX and the hash per frame, diffed.
- **Measured so far (desktop, N = 1, up to 67 fight frames):** frame median 0.70 ms, save median 0.065 ms, load median
  0.105..0.167 ms (p99 0.25), X1 clean: `stamped-after 0`, `dangling 0` on every save and restore, the clock +1 per
  running update, round restarts `clock N -> 1` with the previous key still held by the rings for that update (X3).

### 2026-12-03 (second engineer), 1c986f48..f5298d78: the Vfx containers, slow motion, stage effects, vector contents

Desktop runs unless said; Community exe; ELV/0; Ryu/Guile v Ken/Dhalsim; bot supers 3; seed 5eed0000. Logs
`D:\sfxt-test\lab\runs\<name>.log`.

- **The open Vfx finding was a race (fixed, acbfd591).** The lab named the callers of the getter's "dead" answers outside
  a reclaim (x1-n1-callers): Community 0x8765D1, the getter call inside `Container::vf14` itself, inside a simulated
  update. Every container's VfxDelete task is in the battle's pre job list, and the job list runs one order key's jobs on
  the job manager's worker threads and the calling thread at once (IDA, Steam `JobList_RunWithWorkers` 0x7A4EF0,
  PulseEvent to the workers): x1-n1-threads counted 8 to 9 reclaims per update on a worker. `BattleEffects` kept "inside
  a reclaim" in one member; a reclaim that ended cleared it while another container's reclaim was still asking. Now the
  reclaiming container is thread_local, VfxReclaim runs under one mutex, and owed kills belong to their container. After
  it: no "dead" answer inside an update outside a reclaim (the only caller left is 0x879B24, outside every update, on the
  game thread: the draw), 116 deaths reclaimed through the hold and 98 owed kills repeated by replays in n1-elv-g.
- **Free-slot order (fixed, acbfd591).** n1-elv-e stopped at 977 on two swapped words of `Vfx::Impl::Container #0`: the
  containers' free-slot stacks (entries at +0x464, next free index +0x864, capacity +0x868; IDA S 0x87C960) are in no
  memento, and `Container::vf7` gives born-after objects' slots back in list (spawn) order, reversed on the stack. New
  `game/battle/VfxSlots`: each save keeps every container's free region, each restore puts it back by permuting entries
  (no control-block count changes); an owed reclaim's object leaves the free region and its replay gives it back.
- **Stage effects (changed, acbfd591).** A stage effect made or freed inside a frame now forgets the pools' frames saved
  before it (a restore of one leaves the pools live for that one load) instead of turning the pools off for the battle.
  n1-elv-g met eight on ELV/0 (frames 1280..1370), in pairs: "made in the replayed update of 1280" then "made in the live
  update of 1281", "freed live 1298" and "freed replayed 1298", "made replayed 1320" then "made live 1321". So the stage's
  script reacts to something a restore does not put back (a decor or field actor that runs on live frames only is the
  likeliest): a replay can make a stage effect the first play made one frame later, i.e. **two** effects. OPEN: read the
  caller (Lua `Effect.Create` from `Field::Detail::Actor::vf25`; its trigger) and decide whether DecorFx and its trigger
  are state (saved and replayed) or presentation (made on live frames only, like decor).
- **Slow motion (b15228ef).** E6 now saves control words [13]..[15] (+0x34..+0x40) beside the pause mask. Not yet proven
  across a KO: no synctest run has reached a KO (next step below).
- **Vector contents (a264e8e1).** The mementos' std::vectors are hashed by value in the Local scope. What it found at
  once: the fighter's vector at +0x2030 holds four pointers each record allocates anew (excluded: entry-owned; the
  clones behind them are a known gap); the fighter's boxes at +0x1EA0 (0x50-byte elements) carry a 16-byte payload whose
  meaning follows a kind word (kind 1: floats in one history, two heap words and the floats moved on by 8 in the
  replay, frame 1125): masked per element; a team's empty vector is null in one save and an empty buffer in the next
  (empty is empty). The Peers scope does not hash contents until the two-copy runs list per-machine element words.
- **Guests' caches (f5298d78).** `BattlePatches` calls a match-start listener after every MatchStart; the sidecar passes
  `guests::ResetCaches` to the lab (the integration branch's `BattleStack` must pass it too).
- **The synctest at N = 1 (n1-elv-g):** 494 fight frames, 495 checks, 0 mismatches until frame 1383, which differs in
  `Vfx::Impl::Container #3` arena +0x36 and +0x7E (one byte each, 03/02 swapped between two objects' slices, 0x48
  apart). Not yet read; the next container bookkeeping no memento holds is the likeliest: the list toggle at +0x86A
  (which of the two live lists a new object joins) and the 48-byte group records at +0x8B0 (rings of four objects whose
  positions the getter prunes).
- **Performance (desktop, native Windows).** N = 1: frame median 0.87 ms, save median 0.068 ms (p99 0.11), load median
  0.116 ms (p99 0.20). N = 8 (n8-elv-perf, 24 checks before a Vfx mismatch at 1075): a depth-8 frame 6.0 to 6.5 ms =
  9 updates 4.5 to 5.0 ms + 9 Local hashes 0.70 to 0.83 ms (lab only: netplay hashes every 30th frame in the Peers scope)
  + 9 saves 0.31 to 0.40 ms + the load 0.08 to 0.16 ms; the slowest frame of the run 7.5 ms (an intro frame's own
  update). The core is inside the 12 ms budget at depth 8 on this machine. The integration runs' 135 to 269 ms rollback
  steps under Proton (4 to 17 ms per frame without rollbacks there, 0.55 ms per update here) point at the update itself
  under Wine: every update hands its job lists to the worker threads with PulseEvent and spins with Sleep(0) until they
  finish (`JobList_RunWithWorkers`), and a depth-8 step runs nine updates. `BattleStep::Hash` (f4dd93d1) now times the
  hash; the laptop run of the same N = 8 under Proton (queued for the shared display) measures the update part there.
- **Job lists on the game thread (51fec81d).** The swapped byte at 1383 was two spawns of one update into one container
  taking each other's slots: the jobs of one order key run on the job scheduler's worker threads at once, so their order
  is a race. `SimFrame` now clears the scheduler's worker switch (+0x40 of the singleton, S 0x11D1060 / C 0x11CAE60)
  around every simulated update; the jobs run on the game thread in list order. The determinism engineer's "the Vfx
  mismatch frame moves between runs" (EMBER_DETERMINISM.md: pool slot order per process) has the same root.
- **Proton (laptop, one copy).** n8-proton (workers on, before 51fec81d): depth-8 frames 9 to 11 ms (9 updates 7.3 to 9.4,
  hash 0.85, saves 0.35, load 0.1), frame median 1.28 ms, save 0.098, load 0.154: inside 12 ms. So the integration runs'
  135 to 269 ms steps are not the core's own cost in one copy: what differs there is two copies and the shell on one
  laptop (CPU contention with the workers' Sleep(0) spin, which 51fec81d removes from simulated updates) or a part
  outside the step; the next two-copy run should be split with `BattleStep` (now including `Hash`) and the shell's tick.
  n1-serial-proton (after 51fec81d): frame median 0.96 ms, 117 fight frames, stopped on a Vfx container byte (1006).
- **After the merge of `ember/determinism` (794d12d9), desktop n1-elv-merged:** 316 fight frames, then a fighter vector
  at +0x1FF8 (0x34-byte box elements, heap words from +0x20) differed: masked per element (next commit). The X6
  discovery for the item users and the Tekken/guest matchups must be rerun with the picks really applied (the
  determinism engineer found d2-items and d2-tekken played Ryu/Guile v Ken/Dhalsim).

- **Desktop n1-elv-h (557dee54, the tip):** 495 fight frames, 496 checks, then the first gameplay-side finding:
  `E8 voice #2` +0x2 (0x77 first, 0x75 replayed): the third fighter's voice component (+0x170..+0x178, the last voice
  handle and next event) differs after a replay. The voice chain runs in the sim (R48, `BattleSound`); what feeds it
  that a restore does not put back is the question (a stub's end frame, or a real-sound handle read inside the frame).
  Frame median 1.0 ms, save 0.068, load 0.121; 98 owed kills repeated; 8 stage effects (pairs as above); free-slot stacks
  not put back 2 of 492 restores (a saved free object no longer in its stack: the pending vector, which vf7 clears).

- **Three concurrent copies on the desktop (tip 422814e1; `sfxt-lab-run.ps1 run <name> <s> INSTANCE=n ...`: own data
  folder, instance id and launcher tree per run; free memory above 8 GB checked at each start; about 12.6 GB free with
  all three up):** p3-n1-elv (instance 1, the n1-elv-h configuration) stopped at exactly the same frame (1384), part and
  bytes (`E8 voice #2` +0x2, 77/75) as alone: the synctest is not sensitive to timing or to other copies. p3-n1-uwz
  (instance 2, Training Stage): 284 fight frames, pools on throughout (75 stage effects, now in pairs inside one update
  as well: made twice in the replayed update of 896, twice in the live update of 897), then `Vfx::Impl::Container #3`
  +0x6C 01/00. p3-n1-items (instance 3, Cody/Vega v Pac-Man/Mega Man, bot mix 5, picks applied): 287 fight frames, then
  `Vfx::Impl::Container #0` two words swapped (the free-slot/group order class of 977/1383). Both container findings
  are the bookkeeping of step (1) below.

### 2026-12-03 evening (third engineer), e74113bb..c74e68a8: the E8 voice finding closed, E6 widened, two branches merged

Desktop runs, Community exe, N = 1, three copies at once (INSTANCE 1..3), seed 5eed0000. Logs `D:\sfxt-test\lab\runs\<name>.log`.
A power cut at about 18:20 stopped one round of runs; everything below was rerun after it.

- **E8 voice (frame 1384; the two-copy netplay's only Peers difference at confirmed frame 1920): closed (e74113bb).** Not the
  voice chain. The voice handle is a sound stub's (category | 0xFF00 | serial << 16) and the stub serial is shared by every
  sound of a frame. With `SFXT_LAB_SOUND=1` (v1-sound) the stage's own sound (cat 3 a 31 b 2) played in the replay of 1376
  and again in the live 1377; the reference run (v0-sound) plays it once, at 1377. A stack scan of that play (v1-callers,
  a temporary diagnostic, not committed) named the path: a battle job -> Field::Detail::Actor's script update (S 0x89C2D0:
  "OnReceiveSignal" per queued signal, then "OnUpdate") -> Lua -> Sound::ControlComponent. Gameplay posts stage signals
  (Field vf23) into a queue the next update hands to the script and empties; the queue is in no memento, so a replay ran
  the signals the first play had queued after the stage's turn (one frame early) and posted them again for the next live
  frame. Same cause as the stage effects made twice (replay 1280, live 1281). Rule now: the stage is presentation like
  the decor: its components update on live frames only (RoleOf, row objects.fieldActor), its script update, signal post
  and message handler are skipped in replayed updates (rows effects.fieldUpdate/fieldSignal/fieldMessage, BattleEffects),
  and a sound a live-only actor plays is real at once and takes no stub serial (PresentationScope). **g1-elv: past 1384 to
  595 fight frames; stage effects 4, each once and live (8, in pairs, before).** A stage reaction to an event of a
  mispredicted frame is not undone (as decor, design 4.5); the stage's Lua flow handler (vf0_o72: RoundStart, Finish, ...)
  and vf19..vf22 still run in replays: to watch in the first run across a KO.
- **E6 (c444a64e)**, from the coverage audit: the update control's words [4] (restart request), [7] (DirectorMediator
  slot 21/25) and [12] (draw skip) were outside E6; E6 is now the one region +0x10..+0x40 with each word's reason in
  BattleExtras. Not yet proven across a KO.
- **Vfx container (e74113bb, d84854b5):** the layout is one typed view (`VfxContainer.hxx`, closes the review finding of
  the layout in three files); `VfxSlots` became `VfxBookkeeping`: it also saves and puts back the list toggle (+0x86A),
  the high-water index (+0x866) and the group records (+0x8B0, rings with their control blocks' counts moved right). In
  g2: put back 9506 / 2688 / 3317 container states, left 3 / 0 / 1 (all "laid out otherwise"). **The container stops did
  not move**: g2-elv 1484 `Container #1` +0x12 01/00 (595 fight frames), g2-uwz 1056 `Container #3` +0x3C 01/00 (167),
  g2-items 1176 `Container #0` two words swapped (+0x7C/+0x9C, 287). The byte is an object's alive flag (arena slot +2):
  alive in the first play, dead in the replay. x1 at 1483 (g2-elv): the save of 1483 lists 8 objects, the live update
  makes it 17, the restore "killed 10 kept 7": one object listed at the save is gone after the restore, although
  Container::vf7 (S 0x87BAE0) only unlinks objects born after the key: it was unlinked in the live update by a reclaim
  the hold did not hold, and no restore relists an object (the memento copies the arena only).
- **Orphan audit (c74e68a8):** built (`game/battle/EvaOwners`, lab `eva:` lines) but its owner kinds are incomplete: no stage
  effect actor is in the System's maps (Lua's registry, S global 0x11CC838) and ELV met up to 54 of 65 live effects no
  listed Vfx object holds. An upper bound only; it gates nothing yet.
- **Merged:** `ember/determinism-2` (f459be7d: the attack holder's flags word, E9's seed table, one SaveImage, the seed
  audit; 26 hooks verified) and `ember/coverage` (aa13fbab). check_addresses.py passes on both exes; unit tests 33/33
  (a single 15 s timeout under Wine at -j4 moves between tests from run to run; each passes alone).
- **Performance unchanged** (g1-elv): frame median 1.06 ms, save 0.068 (p99 0.110), load 0.133 (p99 0.238).

- **g3-elv (x1 plus a stack check after each load, b-commit after c74e68a8): the container stop's root is a slot given
  back twice.** From the restore of 1120 on, `Vfx::Impl::Container #1` (capacity 128) comes out of Container::vf7 with
  **next free -1** and both lists empty (`x1: restore 1120: ... stack is not plausible`, every restore after it):
  more slots were given back than taken, so VfxBookkeeping leaves it ("laid out", 3 per run) and every later spawn and
  give-back of that container is off by one entry; at 1484 the replay's object in slot 0 shows one more tick of its
  life counter (arena +2, objects 0x18 apart: 01 first, 00 replayed). The likeliest double give-back: an owed kill
  (BattleEffects::ReclaimShim) is keyed by the object's address, and pooled objects keep their address from spawn to
  spawn: when the replay spawns a new object into the slot of an owed one and the new one is dead but still listed
  (held), the owed kill passes its "dead" test, kills it and gives the slot back, and the reclaim gives it back again
  when the hold lets it go.

### 2026-12-04 (fourth engineer), a9952381..929c4053: the double give-back, late stamps, the hash crash

Desktop, Community exe, seed 5eed0000, runs `D:\sfxt-test\lab\runs\<name>.log`. (PowerShell splits `A=b,c` on the comma:
quote every switch with a comma, `'SFXT_LAB_BOT=supers,3'`, `'PICKS=CDY,BLR,PCM,MGM'`; h1-items ran with picks "CDY BLR PCM
MGM" and stopped on a FileError.)

- **The double give-back (a9952381).** Not the address reuse the third engineer suspected, though owed kills now name an
  incarnation anyway: Container::vf14 asks the alive getter twice, once per listed object (the list pass, which reclaims)
  and once per object of its group rings (to count them). Both answers went through the hold, so the ring pass noted a new
  death for an object the list pass had just reclaimed, and kHoldFrames later a "reclaim" that never happened; a restore
  made it owed and the replay gave a slot back twice. Now only the reclaim's candidates (the objects on its lists when it
  starts, VfxReclaimPass) go through the hold; the ring pass gets the truth and notes nothing. Also: the free-slot stack
  below next free is history (a spawn copies its entry out and leaves it; a give-back overwrites the next one down), so
  VfxBookkeeping writes the saved free region and every give-back from the owner array (counts moved) instead of
  searching it, and GiveBack refuses an object already free. x1 now checks every container's slots at each save after an
  update (free once, listed or pending): h1/i1 runs met no imbalance that outlived its replay. Owed kills per ELV run
  ~170-330, all "killed" (0 slot free, 0 relisted, 0 replaced).
- **Late stamps (929c4053).** A Vfx object spawned after the clock's increment carries the next update's stamp and was
  killed by the restore of its own frame (h1-elv: `stamped-after 1` at save 1967, one object short at 1968). Each save
  names them; BeforeRestore (new step EffectsBefore) lowers their spawn id to the key's hi through slot 12, the arena copy
  writes it back. 1 per run so far.
- **The hash crash (5b0c15a0), from the determinism lane.** BlackOut::Director's +0x10 is a std::deque, not a vector; read
  as {first, last, end} during a blackout it sent the Local hash through the heap into an unmapped page (k7-elv reproduced
  it at 72 s; k8-elv, same config, fixed: a full match). The hash now reads a triple only when first <= last <= end.
  lab/VectorAudit logs any hashed triple that is not a vector (x1). Peers (the product's checkpoints) never read contents.
- **N = 1 now (desktop, bot supers 3):** i2-elv and i2-msr both 3681 = **1964 fight frames** (round 2), stopping on
  `Projectile::Detail::Actor vectors #12` +0x25C (a projectile vector's element bytes). UWZ/0 still stops early (966, 1056
  or 1157, moving with timing): one Vfx object alive (slice +0x14 = 1) after the first play and dead after the replay,
  with no slot-14 alive write in either update (a temporary diagnostic hooked slot 14: none) and the arena exactly as
  saved after the restore (a temporary arena compare: no difference); the writer is still unknown. items (Cody/Vega v
  Pac-Man/Mega Man, mix 5) 2233 (1344 fight frames): the same alive-byte class in Containers #1 and #3.
- **Unit tests under Wine:** `ember-wine --persist` boots one wineserver for the whole ctest run (sfxt-lab-build.sh test):
  4 runs at -j4 since, 33/33 each, and the summed test time fell from 40 s to 13.5 s (the per-process Wine boot was
  most of it). That boot, four at once, is what the 15 s TIMEOUT occasionally caught.

- **Later the same night (b919c7cb..923eacf7).** The projectile's box vector (+0x174, 0x54-byte elements) is hashed per
  element with its payload masked (frame 3681 on ELV and MSR: a heap word in element 2). Stub serials are per sound
  category (eb6628c6): the voice handle E8 keeps no longer counts other categories' sounds (MSR stopped on `E8 voice #1`
  at 5516 before it; the determinism lane's mixed-graphics pair differed in E8 alone). The six headers copied from the
  sidecar now sit in an inline namespace: once one copy diverged, the linker merged it with the sidecar's original and every
  run died of heap corruption (0xC0000374) a minute in (n1-*). One header holds the rollback window (RollbackWindow.hxx).
- **The first full match at N = 1 (desktop, MSR/0, Ryu/Guile v Ken/Dhalsim, bot supers 3; n2-msr, n4-msr): 10487
  frames, 8146 checked, 0 mismatches, result final at 10487**, through two KOs, three round changes and the match end (E6
  crossed a KO and slow motion here). Frame median 2.7 ms with three copies on the machine, save 0.057, load 0.136 ms.
- **ReplayAudit (923eacf7, x1):** after every replay, compared with the first play: fighters' poses differ by float noise
  only (largest 0.0016: not visible); the **Eva pools differ after 826 of 8146 replays** (mostly one more live effect after
  the replay with the same seed: an effect the first play ended survives the replay; sometimes one more created), and in
  that match the pool reached 256 live effects with up to 256 orphans. Not wall-clock timing (a 16 ms sleep before every
  replay changes nothing: e1-msr, same frames, same counts) and not the live-only stage and decor (running them in replays
  too: e2-msr, still differing). This is the open root of the remaining Vfx alive-byte stops (ELV 2219, items 2233-2239,
  UWZ 966..1173) and of effects that come back after a rollback.
- **Depth 0, no loads (b0-hold, MSR full match): effects in the pool peak 49 of 256, mean 10.7, orphans 0 at the end**; the same match with the hold off (a temporary
  switch, b0-nohold2): peak 40, mean 8.6. The 16-frame hold of dead objects keeps about two more effects alive on average. The
  hold does not starve the pool without rollbacks. **With a load every frame (b1-hold, the same match at N = 1) the pool is
  nearly full all match: peak 256, mean 218, 19,699 saves at 250 or more**: effects leak under rollbacks (the replay
  divergence below), so in netplay with frequent rollbacks new sparks would be refused; top of the next step. The missing sparks in Kate's still (a desktop determinism copy, depth 0)
  are a desktop presentation matter: the laptop copy of the same battle draws them (determinism lane).
- **Presentation under a depth-1 load (Kate's "sudden restore of a few frames"):** Decor::Detail::Actor and
  Field::Detail::Actor have no memento (never recorded, never restored, updated on live frames only); fighter poses are
  restored and recomputed (noise only); View::Director (camera) is in a memento, hashed, simulated in replays; the Eva
  effects are the only presentation state a load puts back that a replay does not reproduce (above).
- **Field evidence (BUGSINK_TRIAGE.md):** the #1/#11/#18 loop (Community +0x3a3a16/+0x3a3f1f) is `XG::SFTK::Event::vf18`
  (C 0x7A3950 = S 0x7A41C0: dispatches an event by its state +0x30 through a static table) and
  `XG::SFTK::CompositeEvent::vf0_o4` (C 0x7A3D90 = S 0x7A4600: walks a std::deque of child events at +0xA0), reached from
  `XG::SFTK::App::GamePhase::vf4` (C 0x4036E0) under WinMain: the app's event tree, not System::Update. Our core runs only
  System::Update in a replay; whether a battle event can name an object a restore removed is not yet checked.
- **Coverage audit item 3 (static reading, no lab verdict yet):** Input::Detail::Director +0x200D4..+0x20104 is an 8-entry
  float ring {cursor +0x200D4, tail +0x200D8, samples +0x200DC..+0x200FC, min/max/sum +0x200FC..+0x20104} that S 0x829150
  fills every 60 frames from the online session object's slot 8 and S 0x827630 turns into the native input delay: offline
  (our battles) there is no session, nothing is pushed and the sum stays 0. Expected verdict: not state in our battles; the
  lab word watch that proves it is not built.
- **Hash crash (5b0c15a0):** BlackOut's std::deque read as a vector, see the commit; lab/VectorAudit checks every hashed
  triple after each x1 save.
- **Rig note:** concurrent runs must use one installed build (the launcher copies the sidecar to
  `SfxtSidecar.run.dll`, which a running copy keeps locked: a run started later silently uses the old build).

### 2026-12-04 (fifth engineer), 8d35e24e..: the effect leak, the camera, the group records, the stage's effects

Desktop runs unless said, Community exe, seed 5eed0000, Ryu/Guile v Ken/Dhalsim, bot supers 3, logs
`D:\sfxt-test\lab\runs\<name>.log`. Instances 1 and 2 of the desktop rig were unusable after an interrupted start (no log,
or a crash in a half-hooked lab): runs used INSTANCE=3 and 4, whose data folders hold a copied save. At most two of ours at
once next to the determinism lane's two copies: with five copies starting together the game data fingerprint took 27-56 s
and the menu walk missed the Versus ("hung").

- **The effect leak (8d35e24e).** A Vfx object's link to its Eva effect is three words of its ParticleVisualComponent
  (+0x104 resource, +0x108 EmEffectEcb, +0x10C control block: S 0x86FC50 sets them, the kill S 0x86FA10 destroys the Ecb
  and clears them); the visual's memento (VisualComponent vf24/vf25) records only the elapsed frames. A restore put the
  pools back and the arena back, not the link: the replay's owed kill destroyed nothing (the effect leaked, an orphan), and
  an object killed after the frame came back with no effect (dead at once: vf9 answers 0 without a link). Fix:
  `VfxEffectLinks` saves every container object's link and puts it back after a restore that brought the pools back, with
  no control block (only the spawn and the kill read +0x10C, both take a null one). MSR/0, N = 1 (c1-msr, to its stop at
  3809): pool peak **40 of 256, mean 8.3, 0 saves at 250+** (before, b1-hold: 256, 218, 19,699; depth 0, b0-hold: 49,
  10.7), orphans peak 8 (before 256; the 8 are the stage's own effects, which the audit cannot attribute), 281 links put
  back, 363 owed kills. Integrator, two-copy delay 0 (fe40318): extra effects after a replay 0, orphans 0/0/0 over three
  battles.
- **The camera (49598767).** Camera::Detail::Actor (S vftable 0xE3755C, C 0xE3252C) has no memento and its own update
  (slot 1, S 0x8A2D70 / C 0x89DB90) runs in every simulated update, easing three EmCamera objects from their own last
  output; View::Director copies their view and projection into its memento each update (S 0x82B850), and HashMasks masked
  View::Director whole. A load left the camera where the first play took it and every replay stepped it again. Measured
  (a1-msr, ReplayAudit's new camera compare): the memento differed after **2091 of 2093** replays from the first fight
  frame, up to 0.395 (+0x10..+0x50 view, +0x50.. projection). Fix: gap region E12 (BattleExtras: the actor's +0x74..+0x128
  and each EmCamera's +0x4..+0xE0, plain data; the current-camera shared_ptr stays live); View::Director and E12 hashed in
  Local, masked in Peers (the display aspect feeds the projection: Display_IsWide, S 0x11D06F8). After: c1-msr N = 1
  2093 checks and c2-msr N = 2 193 checks, the camera differs after **0** replays, no camera mismatch with the camera
  hashed. Integrator, two copies at delay 0 (fe40318): pictures of the same frame p50 0.11 / p99 1.49 / max 2.29 grey
  levels (before 3.6-8.7 / 47-50 / 51-58); the camera changed in a correction 0 times. The N = 1 full-match evidence
  (8146 frames, 0 mismatches while the camera was off every replay) says no fighter limit reads the camera once R25's
  projectile clamp is patched: evidence, not a proof for every corner.
- **Group records (510b59df).** c3-msr stopped at 3809, four objects alive in the first play and dead in the replay
  (Container #1, slices 0x18 apart); the new reason count said `groups: too many 64`: VfxBookkeeping kept 16 group records
  and left more as they were, so the replay's listing (S 0x87BD20) found a ring full and marked its oldest dead (slot 14).
  Now one record per object (128). c4-msr: past 3809 to 3977, `groups` all 0.
- **The stage's own effects (77062e65).** EffectTrace (SFXT_LAB_TRACE) showed the "effect made one update
  early at 938" and the 3977 stop are the stage: Lua Effect.Create (C+B51A7E) and the DecorFx deleter (C+B510FC) run in
  live updates only (the stage script is live-only since e74113bb), the guard forgot the pools' saved frames, and a load
  behind it left every Vfx effect a frame ahead for the replay to tick again (effects ended early: c5-msr 3977 Container #3
  slot 1, c4-items 2286 Container #1 slot 1; the integrator's "fewer effects after a replay" on UWZ). Now DecorFx actors run
  on live frames only, EffectState tags the entries the live-only stage code allocates (LiveOnlyEntries) and a restore
  keeps them as they are while restoring the rest (free stacks and live list rebuilt; a slot conflict leaves the pools live
  and is counted). The Eva manager's seed is now set from the battle seed at BeginBattle (two copies drew different
  particles on 268 of 1,527 confirmed frames), and a stage effect draws no Vfx seed. Unit tests: four EffectState cases.
  In game, PARTIAL: laptop Proton s1-msr N = 1, all 160 restores kept the stage's entries, 0 conflicts, no Vfx stop, then a
  stop at 1048 on `Chara::Detail::Actor vectors #2` (element words +0x1E4, +0x374, +0x3C4: 0 first, a heap-looking word
  90b29214 replayed): a vector the hash reads by value whose elements hold a pointer on Proton (not met on the desktop).
- **Merge (60056e29).** ember/integration 05204bfd: the lab runs on BattleStack; built against sfxt/lib 2a7852bd3 (the lab
  tree's own library worktree `/mnt/games/sfxt-build-game/lib`); 42/42 unit tests. The product sidecar needs fmt, spdlog
  and zlib1 beside it (0xC0000135 without them) and its shell takes no test presses: both run scripts now install the DLLs
  and enter the Versus with DevLaunch's `command.txt` "versus" when the log says `shell: shown`.
- **Lab additions (9f82dfbb):** ReplayAudit's camera compare and a save ring of two windows (with four it compared nothing at
  depth 8: review finding); EffectTrace; a periodic `effects:` line (live, peak, orphans, held, spawns/creations asked and
  refused, kills, destroyed); after a battle's System is gone, how many effects stay live for the next battle.

### 2026-12-04 (sixth engineer), fc7547e4..: the 1048 stop, the stage's slots and seeds, profiles, coverage

Desktop runs (native Windows, Community exe, INSTANCE=3/4, seed 5eed0000, Ryu/Guile v Ken/Dhalsim), logs
`D:\sfxt-test\lab\runs\<name>.log`; each run's sidecar MD5 is in the notes below. The run script now takes MATCHES=n on the
product line (the shell takes the next Versus by `command.txt`, not by a press).

- **The 1048 stop (fc7547e4).** Not Proton-only: p1-msr and p1-uwz (desktop, 77062e65's build) stopped at 1048 too, on
  `Chara::Detail::Actor vectors #2`. The fighter's vector at +0x1C94 holds 0x54-byte boxes, the projectile's +0x174
  element: a 24-byte payload of floats or the game's own heap words (+0x3C, +0x44, +0x48), +0x44 read 0 in the first play and
  a heap word in the replay. One constant for both vectors now, the payload masked per element with the reason.
  (2026-12-04: narrowed to the embedded RectangleCollision's four words, +0x3C..+0x4C; the entry's hit count +0x4C and
  pending-hit flag +0x50 are hashed; since the eleventh engineer one rule for the three Action holders, HashMasks.cxx
  `ActionHolders`.)
- **The stage's slots and seeds (735006cf).** A live-only scope turns the pools' free regions over: the stage allocates the
  entries free longest and gives them back at the bottom; a restore puts the stage's frees there too. The Vfx effects of a
  frame take the same slots in its first play (the stage ran) and its replay (it did not). BeginBattle draws every live
  effect's own seed (Ecb +0x84) from a stage stream seeded by the battle, and every live-only scope draws from that stream:
  the stage no longer draws the Vfx stream as this machine's prediction left it, nor keeps seeds from each process's
  history (the two-copy picture difference after the seed change: 42 of 1,276 confirmed frames; not yet rerun). One restore
  path. SavedDigest covers the Vfx effects only, in parts.
- **Lab (997bdbf4):** the orphan audit counts the stage as an owner kind and runs after the replay; ReplayAudit compares the
  Vfx counts and names the differing digest part; the clock's window line gives each step's median/p99/max.
- **Bot profiles and coverage (85c0d3b4, a405704e):** LabBot.hxx: `standard` (default: no Cross Art, no Pandora, no Cross
  Assault), fireballs, supers, crossarts, pandora, assault, tags, throws, corner, idle; no profile but pandora and crossarts
  presses MP+MK with two downs in the 14 frames before it. lab/Coverage logs `coverage: battle N:` (scene requests by name,
  the stage's signals and messages, the Match director's tallies) and the run's totals; GameBattle::SetSignalWatch is the
  one seam for the synctest and room battles.
- **Save cost (desktop, quiet, MSR N = 1, r1-msr):** the save's effects step median 0.045-0.058 ms, p99 0.07-0.12, max
  0.12-0.30; the whole save median 0.08-0.12, p99 0.15-0.19. Flat. The integrator's 4.6-4.9 ms was two pairs on one laptop.

| Run (sidecar MD5) | Stage, bot, N | Frames checked | Mismatches | Effects (peak / mean; no-load baseline) | Orphans after replays | Stage in the way | Vfx counts differ after a replay | Left live after the System |
|---|---|---|---|---|---|---|---|---|
| p1-msr, p1-uwz (77062e65 build 3df8a06e) | MSR/0, UWZ/0, supers 3, 1 | 160 each | 1 (1048, vectors #2) | - | - | 0 | - | - |
| q1-msr (395af235: fc7547e4) | MSR/0, supers 3, 1 | 8,146 (match 1 of 2) | 0 | 49 / 12.1 (49 / 10.7) | 18 (stage not yet an owner) | 16 | 858 | 0 |
| r1-msr (49325805: 735006cf without the seeds) | MSR/0, supers 3, 1, two matches | 16,292 | 0 | 49 / 12.1 | 12 (audit then after restores) | 0 | 0 | 0 |
| r1-uwz (f123cf42: 997bdbf4) | UWZ/0, supers 3, 1, two matches | 16,292 | 0 | 64 / 15.6 | 0 | 0 | 0 | 3 (see below) |
| g1-msr-corner (9f3d2247: a405704e) | MSR/0, corner 3, 1 | 8,555 | 0 | 32 / 6.8 | 0 | 0 | 0 | - |
| g1-uwz-std (9f3d2247) | UWZ/0, standard 3, 1 (3 rounds) | 6,524 | 0 | 66 / 14.2 | 0 | 0 | 0 | - |
| h1-uwz-pandora-n2 (4152f969: d889dd65) | UWZ/0, pandora 5, 2 | 264 replayed (132 checks) | 1 (1152: Vfx::Impl::Container #12 +0x12, 20/1f) | 18 / 5.9 | 0 | 0 | 0 | - |
| h1-jur-corner-n4 (4152f969) | JUR/0, corner 7, 4 | 576 replayed (144 checks) | 1 (1462: Container #6 +0x12, 21/20) | 7 / 2.5 | 0 | 0 | 0 | - |
| h2-msr-std-n2 (4152f969) | MSR/0, standard 3, 2 | 234 replayed (117 checks) | 1 (1122: Container #6 +0x12, 14/13) | 13 / 3.1 | 0 | 0 | 0 | - |
| h1-uwz-ref (4152f969) | UWZ/0, standard 3, 0 (reference: no load) | - | - | 66 / 12.2 | 0 | - | - | 3 |

Notes. The pool digest still differs after a replay with equal counts and slots (3,442 replays a match on MSR and UWZ with
supers; 642 corner; 1,232 standard): the Ecb bytes alone differ, words +0xA0..+0xAC (three floats; the world matrix at
+0x30 is equal), from the first effect born near a fighter: likeliest a position the effect takes from a fighter's bone,
whose pose a replay reproduces only to float noise (ReplayAudit: poses differ by up to 0.0016). Unproven. UWZ leaves 3 effects
live after the System is gone (MSR 0), and so does the reference run with no load (h1-uwz-ref): the game's own. The
reference run's Match director tallies equal g1-uwz-std's word for word: the synctest at N = 1 played the reference battle. Coverage of g1: no FloorChangeDemo on MSR/0
with the corner profile (2-0 by KOs in the corner): what triggers a floor change is still to find (other stages: JUR, HFP; or
the forced floor). Match director tallies: word [13] counts rounds won (2 and 1 in the 2-1 battle), words [8]/[9]
(AssaultStart/PandoraStart by the handler's order) 0 with standard and corner; the stage signals carry no std::string
where the first build looked (fixed to read +0: rerun owed).

**Depth 2 and deeper stop on one class (d889dd65's build, desktop).** Every run at N >= 2 stopped within 300-600 fight frames
on a Vfx container's first object slice, arena +0x12 (slot 0, byte +2, a per-object frame counter): the first play is one
tick ahead of the replay (UWZ N = 2 Container #12 20/1f; JUR N = 4 and MSR N = 2 Container #6 21/20 and 14/13). N = 1 never
meets it (r1-msr, r1-uwz: 32,584 frames). So something a 2-deep replay does differs from a 1-deep one for a pooled object
that lives across the window: the candidates are the reclaim hold's answers for an object that dies inside the window (the
hold is 16 frames, the owed kills are per update), the late stamps (BeforeRestore lowers spawn ids only for the restored
frame's own objects), and the stage's live-only code (a replay of two updates runs it in neither). Not yet read.

**Coverage, what the names say.** With the posted object read as a std::string the stage's signals are gameplay events
the stage reacts to: ROUND_START, FLOOR_START, INTRO, COMBO, BLOW, BOUND_S (a bound: wall or ground), TORNADO (a launcher's
whirlwind); the messages are the flow's (Flow:BattleStart, Flow:MatchStart, Flow:RoundStart, Flow:Ready, Flow:Fight,
Flow:IntroDemo). The Match director's events (PandoraStart, AssaultStart, Counter, ThrowThru, Change, ...) do not reach the
stage: they show only in its tallies, whose words are not all named yet ([13] = rounds won; [8] and [9] are AssaultStart
and PandoraStart by the handler's order, unconfirmed: the pandora run stopped before any fighter was low enough). No floor
change yet: MSR/0 and JUR/0 with the corner profile ended rounds by corner KOs without a FloorChangeDemo request.

### 2026-12-04 (seventh engineer), e2f24dc3..: the depth 2+ stop, sound handles, the R2 ladder

Desktop runs (native Windows, Community exe, INSTANCE=3/4, seed 5eed0000, Ryu/Guile v Ken/Dhalsim unless said), logs
`D:\sfxt-test\lab\runs\<name>.log`; Proton runs on the laptop rig (`~/sf4/scratch/sfxt/lab/runs`). Every run below is a
whole match (or three) to its final result unless it says otherwise.

- **The depth 2+ stop had two causes, both state no memento held (e2f24dc3).** New lab tools found them: ArenaWatch
  (with SFXT_LAB_TRACE: every Vfx arena word a traced update or restore changes, by slot, with the object's visual and
  link, and the Eva pools after a traced restore against the first play's start) and EffectTrace's deaths (Actor slot
  14) and cancel requests (Container slot 22).
  1. *Sword trails.* MSR N=2 1122: the slot's object was a Vfx::Impl::TraceVisualComponent's (no particle visual: Ecb 0),
     alive with its age one tick behind because the replay of 1120 killed it one update early. Its trail lives in a second
     effect engine, XG::Eva::EmTraceEngine (S 0x11CFFA0 / C 0x11C9DA0), which nothing saved: a restore left every trace
     as the last update left it and each replayed update ticked it again, so after a load d frames back a trace had d ticks
     too many and ran out early. At depth 1 the one extra tick never reached a trace's end before its age did. New
     game/battle/TraceState (the engine's words +0x4..+0x184, its four pools' run records and their live entries, a byte
     copy as EffectState does for Eva); VfxEffectLinks also keeps a trace visual's link (same three words), each kind put
     back only with its own engine. Trails per match: 9,682 saves, every restore restored (missed 0), peak 28 live runs,
     86 KiB.
  2. *Cancel requests.* MSR N=2 4879: a Vfx object died one update early through the "VfxCancel" task (Vfx::Impl::Manager
     vf12 -> Container::vf13, S 0x87C880) because its visual's cancel request (+0xB8 of the visual at the object's +0x60;
     Container::vf22 sets it for a cancelled move's objects) made in the first play's update of F+1 survived the restore
     to F. Saved and put back with every frame (VfxEffectLinks).
- **Sound handles held by the game's components (e3c7db3d, e933625e): the restarted and missing sounds.** The sound lines
  now name each play's and stop's callers (a stack scan; the game keeps no frame pointers), and a depth-1 synctest with
  SFXT_LAB_SOUND=1 shows directly whether the replay repeats every stub play and stop of the first play
  (`scratchpad sound_asym.py`; frames the synctest replayed only: the KO and round-change frames are never replayed).
  UWZ pandora: 26 plays and 23 stops of the first play were not repeated. Causes: words that hold stub handles, in no
  memento (the coverage audit's MISSING rows): a fighter's UniqueControlComponent's looping sound (+0x6C; ALS a second at
  +0x70; cue -2, Pandora's and a character's own; S 0x8A49E0) and the voice slots of every Action::SoundControlComponent
  (+0xA4..+0xE0: a new play of a slot stops its last sound, a state change stops slot 1; S 0xBAB7B0, S 0x8AAFC0), which
  fighters and projectiles (Projectile::Detail::Actor::vf3, S 0xB54CE0) both own. A restore left the first play's
  handles there: the replay did not play the loop again (its real sound started and was let go every other frame: the
  integrator's missing cue -2) or stopped the wrong voice and the older one played on (the "restarted" lines). New gap
  region E13 (BattleExtras), the holders told by RTTI name; after it 0 and 0 (UWZ pandora, a whole match) and 0 and 0
  with fireballs (MSR, 678 plays, 388 stops).
- **Sounds of mispredicted frames: the rule is SF4 Ember's, unchanged.** SF4 Ember (sf4-nightly
  `fSoundPlayerManager::SyncState`, src/sf4e/sf4e__Game__Battle.cxx, called before every live step): a real sound starts
  at once for every live stub, and a real sound no stub claims any more (its frame was rolled back away and not replayed)
  is stopped at the next sync; a queued stop matches its instance by arguments and start frame. BattleSound::Sync with
  kAllConfirmed (GameBattle::AfterFrame) does the same after every outer frame ("let go"), and its stops match the
  instance the same way. So a sound of a mispredicted frame is heard for the frames until the rollback, as in SF4.
- **Scene changes are refused, not restored.** SFXT_SYNCTEST=N,...,everyframe also goes back to frames that ignore the
  inputs (BattleGame::Loadable): any Fight-scene frame. A load of a frame saved outside the Fight scene (the intro,
  RoundResultDemo, FloorChangeDemo) is refused with its typed reason (`game: the battle's state cannot follow GGPO: a
  load of a frame saved outside the Fight scene`): y1-msr-everyframe-n2 stopped on it at frame 0, as designed. GGPO never
  loads there (inputs ignored).
- **Coverage (8771e013).** The Match director's tallies are read at every scene change while the director lives (a room's
  session closes after it is gone) and named by what counts each word (S 0x81A930): `attack 0x20/0x40/0x80/0x100/0x2`
  (an "Attack" event by the attacker's move flags), `gem command hit`, `gem other`, `gem`, `AssaultStart`,
  `PandoraStart`, `Reversal`, `recoveries` (ThrowThru, QuickStanding, CancelChange, FrontRise), `Counter`, `rounds won`.
  Seen so far: PandoraStart (pandora profile: 3 fighters), Reversal, recoveries, Counter, attack 0x20/0x40/0x2. Never
  seen: AssaultStart (the assault profile did not trigger one), attack 0x80/0x100 (supers and crossarts profiles: none:
  likely no meter or the inputs miss), gems. Tags: no source yet (HudResync's change hook never fired in a lab battle; the
  Team actor's words do not change on a tag).

| Run | Where | Stage, bot, N | Fight frames | Checks | Frames compared | Mismatches | Frame ms median / p99 / max |
|---|---|---|---|---|---|---|---|
| t10-msr-n2 | desktop | MSR/0 standard 3, 2 | 6,524 | 3,263 | 9,787 | 0 | - |
| u1-uwz-pandora-n2 | desktop | UWZ/0 pandora 5, 2 | 12,219 | 6,111 | 18,331 | 0 | 1.64 / 4.89 / 10.52 |
| u1-jur-corner-n4 | desktop | JUR/0 corner 7, 4 | 7,993 | 1,998 | 9,989 | 0 | 1.28 / 5.79 / 10.83 |
| v1-msr-n8 | desktop | MSR/0 supers 3, 8 | 7,151 | 895 | 8,049 | 0 | 1.39 / 9.64 / 11.59 |
| w1-uwz-tags-r8 | desktop | UWZ/0 tags 4, random 1..8 (seed 77) | 7,478 | 1,639 | 8,871 | 0 | 1.44 / 9.32 / 12.59 |
| x1-msr-tags-mis | desktop | MSR/0 tags 4, random 1..4, mispredict | 7,478 | 2,926 | 10,236 | 0 | 1.43 / 8.59 / 10.59 |
| z3/z4-uwz-pandora-sound | desktop | UWZ/0 pandora 11, 1 | 9,504 | 9,504 | 19,008 | 0 | - |
| z5-uwz-pandora-sound-n2 | desktop | UWZ/0 pandora 11, 2 | 9,504 | 4,753 | 14,258 | 0 | - |
| z6-msr-fireballs-sound | desktop | MSR/0 fireballs 2, 1 | 3,835 | 3,835 | 7,670 | 0 | - |
| t11-uwz-tags-n2 | desktop | UWZ/0 tags 4, 2 | 7,478 | - | - | 0 | - |
| p1-msr-n2 | Proton | MSR/0 standard 3, 2 | 6,524 | 3,263 | 9,787 | 0 | 2.73 / 10.19 / 13.94 |
| p2-uwz-n8-supers | Proton | UWZ/0 supers 3, 8 | 7,151 | 895 | 8,049 | 0 | 2.04 / 11.85 / 19.08 |
| p3-jur-r8-mis-pandora | Proton | JUR/0 pandora 5, random 1..8, mispredict | 12,219 | 2,707 | 14,880 | 0 | 2.04 / 16.35 / 25.61 |
| p4-msr-n4-assault (match 1) | Proton | MSR/0 assault 6, 4 | 4,691 | 1,174 | - | 0 | 2.12 / 12.23 / 34.97 |
| L1-msr-n2-3m (three matches) | desktop | MSR/0 supers 9, 2 | 3 x 4,831 | 7,246 | 21,738 | 0 | 1.47-1.54 / 4.48-4.68 / 10.83 |
| p5-msr-n8-3m (three matches) | Proton | MSR/0 throws 8, 8 | 3 x 8,298 | 3 x 1,040 | 3 x 9,348 | 0 | 2.28 / 15.7 / 21.0 |

A rematch in one process replays the same seed, so the three matches of a set are the same battle (they prove the
rebind and the replays repeat, not variety: give each run its own SFXT_LAB_SEED or bot seed). The Proton battle equals the desktop's frame for frame (p1 and t10: the same 9,041 frames, 6,524 fight frames and 3,263
checks; p2 and v1 the same 9,744). Proton timings are with the integration, determinism and training lanes' copies on the
same laptop (load 9-16). **Depth 8 on the desktop:** the slowest frames are 12.3-12.6 ms (2 of 8,962 in w1), and their
parts say why: update 6.8-6.9 ms (nine game updates), hash 0.83-0.89 ms (nine Local hashes: the lab's alone; netplay
hashes every 30th frame in Peers), effects 0.61-0.78 ms, mementos 0.32-0.37 ms. Without the lab's hashes the same frames
are 11.4-11.7 ms: inside 12 ms in the product's configuration, not with margin.

### 2026-12-04 (eighth engineer), fcb1e01f..: All floors, coverage readers, the R2 fill, E14, E15, parked sounds

`ember/integration` 245c8883 merged (fcb1e01f): the lab's developer launch takes `STAGE=<code>` as All floors
(`<code>/<n>` a fixed floor), and both run scripts default to it, so every MSR, HFP and JUR battle changes floor after
a KO round. Runs are now driven by queues, unattended: desktop `laptop-setup\windows\sfxt-lab-queue.ps1 <instance>`
(three slots, queue `D:\sfxt-test\lab\queue.txt`, results `D:\sfxt-test\lab\results.txt`), laptop
`laptop-setup/linux/sfxt-lab-queue.sh <rig>` (rigs `~/sf4/scratch/sfxt/lab`, `lab2`, `lab3`; queue and results in
`~/sf4/scratch/sfxt/lab-queue`); each run's rows by `sfxt-lab-summary.py`, the R2 table by `sfxt-lab-r2.py
<results>=<where> ...`. The Linux run script no longer claims the display unless the run grabs shots, and takes
`LAB=` for further rigs. Laptop runs before 05:00 UTC ran the default picks and stage (UWZ, Ryu/Guile v Ken/Dhalsim:
the queue passed PICKS/STAGE as arguments, which the script reads from the environment; fixed), with their own seeds and
profiles: still distinct battles.

- **Coverage readers (d384a9b5).** lab/TeamWatch after each live frame (synctest) and each first play (room
  matches): `tag-in kind K` (fighter +0x1ACC off point going to 0, kind +0x1AB8), `assault entry (starter|partner)`
  (+0x1AD0), `move 0xNN` per kind bit coming on in the fighter's move flags (+0x94: what the Match director tallies hits
  by), `gauge bars max team N` (Team StatusComponent +0x30, 16.16, 400 a bar). `SFXT_LAB_GAUGE=full` keeps both gauges
  at three bars before every update (first play and replay alike); bot profile `mirror` (side 1 plays side 0's pad
  turned round); `SFXT_FORCE_GEMS=a.b.c` equips gems (7bdc7ac7: `LaunchFighter.gems`, rooms keep none; ids from the
  gem table at S 0xF3B500: 312 = speed after 5 s, 6 = damage after 3 special hits, 26 = after 5 blocks, 509 = an
  assist, probably auto throw escape). Verified: Match tally word 8 `AssaultStart` is Cross Assault (c1: 11 tallies,
  11 starter and 11 partner entries); tally "gem" counts boost starts and "gem other" assists. The battle line was
  cut at the log's 512 bytes (tags and moves lost): split into 400-character lines, plus `round end kind K` (time
  state +0x4D8) after each Finish (5b9345f3). With the whole line: `round end kind 2` is the double KO; the move
  kinds seen are 0x1, 0x2, 0x4, 0x10, 0x20, 0x40, 0x800, 0x1000 (0x1000 = a move record with no flags); 0x100 shows in
  the Match tallies wherever Super Arts are possible (likely Super Art), 0x80 never (Cross Art?). Tag-in counted only
  2 in a mirror battle with a raw tag every 5 s: +0x1ACC is NOT the point marker (it is likely the waiting/ring-out
  state only); the tag reader is still to find (next candidate: the Team's point index the HUD reads, or each
  fighter's ActionComponent state id 17 = ring out vs active).
- **E15 (fixed, 101c98a8; proven: m1, the c5 battle again, passed frame 7962 to its final result, a draw, at N = 1).**
  "RoundDoubleKODemo" (17 characters) is the only scene request longer than 15: the scene machine's std::string moves
  to the heap and stays there for the battle. FlowState::PutRequest refused heap strings, so after a double KO every
  load across a later scene change failed ("the scene machine did not return to Fight": c5, UWZ mirror, N = 1, frame
  7962, 2,450 frames after the double KO at 5506). In netplay that ends the session at the first rollback across a
  KO after any double KO. The text now goes into the live buffer (inline: the saved bytes as before).
- **E14 (open): Vfx::Impl::Container #1 differs during a super freeze.** c1 (UWZ assault, full gauge, N = 2, frame
  2797; d1 reproduced it with battle 2's seeds as battle 1), a8 (JUR fireballs, NO gauge setting, random 1..8 +
  mispredict, frame 6627), p19 (Proton, UWZ crossarts, full gauge, N = 1, frame 7820). In the first play of the freeze's
  first update one effect request spawns 12 Vfx objects (resources 27 and 28 on six bones, S 0x872A00 ->
  Manager::vf17 per part) into Container #1 and the group rings kill the 12 oldest; the replay never asks for the spawn
  (Container::vf11 not called). Ruled out: the 32 x 128 link limit, the reclaim hold, late stamps, owed kills, cancel
  requests (all counters 0, cancels equal in both plays). Candidates: some unsaved state on the issuing side; the
  stage's live-only Lua (`Effect.Create`, C+B51A7E) spawning into a hashed container; the Vfx SignalComponent's
  duplicate filter (Manager +0x14 vector, unsaved, S 0x872640). The trace now logs each spawn's callers: rerun d2
  (queue-next) and read who asks for the 12 spawns in the first play.
- **Sound (f5a685d8): a sound no stub claims is parked for 3 Syncs.** The integrator's t2-k5-d0 B frame 5430: two
  rollbacks in a row whose predictions differ took a hit sound away and gave it back; Sync had stopped the real sound
  and started it again 2 frames late. Now the parked sound is retaken when its stub (handle, args, frame) comes back;
  the tally line counts parked sounds and real starts made twice for one stub. The other item (frame 4584, cue 37
  on B only) is SF4 Ember's rule, not a gap: the game itself cut that voice 2 frames later inside A's replay window.
- **Not done this session:** depth-8 time (the effects save step's four parts are not timed apart: books, links,
  traces, pools; the hitch lines show update 10.1 ms of 12.4 for nine game updates, effects 0.6), the K.O. banner,
  the integrator's review items, the Ecb +0xA0 floats, pre-touching the first save.

### 2026-12-04 (ninth engineer), 668ce87f..: E14 fixed, frame-keyed netplay bot, coverage readers, the effects save timed

Laptop (Proton) rigs lab, lab2, lab3 and the desktop's three slots, queues as before (`laptop-setup`); the laptop was
yielded to another session at ~12:50 UTC (its last runs ended "exited" after a minute: counted only for what they
compared). Builds: `ceb4dd10` (E14 fix, coverage readers; R2 fill from 11:50 UTC) and `c12966ad` (ember/game c52d8b53:
the merge of `ember/integration` df6cc0d0 and c52d8b53, which saved no effect links: every run on it is discounted and
re-queued) and `0352b6ce` (6d6a22dd: the desktop queue from 13:13 UTC).

- **E14 (fixed, 668ce87f).** The stack scan (game/battle/CallerScan.hxx, eaecdc82: the sound module's technique, now
  shared and bounded by the thread's stack base) named the 12 aura spawns' path in the first play: System::Update ->
  the "VfxCancel" job (Vfx::Impl::Manager::vf12 -> Container::vf13, S 0x87C880) -> S 0x876A60 -> S 0x875AC0 (mask 1: the
  resource's "on cancel" events) -> S 0x874EB0 -> Coordinator::vf12 -> the manager's handler S 0x873B90 -> S 0x872A00 ->
  Manager::vf17 -> Container::vf11. S 0x875AC0 fires those events only while the visual's +0xBC is set, a gate S 0x875E00
  works out in the object's own update; the cancel sets the arena flag 0x40000000, the first play's next update cleared
  the gate, and a restore left it cleared (no memento holds the visual's own words), so the replay's cancel fired
  nothing. The visual (Vfx::Impl::SettingComponent's layout, S 0x874DB0) keeps three such words: +0x9C time scale, +0xB8
  cancel request (already saved), +0xBC events gate. VfxEffectLinks now saves and restores all three. Proof: the d2
  battle (UWZ assault, full gauge, N = 2, Proton) passes 2797 to its final result (15,408 frames compared, 0
  mismatches); a8's battle on Proton (JUR fireballs random 1..8 + mispredict) three matches, 21,617 compared, 0 (not
  the desktop's battle exactly: the rigs' saves equip different gems); q12 (JUR throws N = 1, BSN/VEG/OGR/RAV), which
  stopped on Container #10 on the old build, ran three matches clean; every supers, crossarts and assault set since
  (R2 table) is clean.
- **Double KOs in netplay (e351c1a1).** The integrator's mirror pairs never double-KO'd because NetplayBattle asked its
  PadSource for the next pad at every step, stalls and synchronising included: each copy's bot ran ahead by its own
  stalls. PadSource is now PadFor(side, sessionFrame) (the bot's pad for frame F is its (F + 1)-th; battle n plays the
  seed moved on by n - 1 steps). `SFXT_NETPLAY_BOT=mirror,<seed>` on both copies with one team on both sides and one
  fixed delay gives double KOs (DEV_SWITCHES.md); in the synctest the mirror profile already ends every round so.
- **Coverage readers (cb5fc198).** Tags: a side's point index changing in the cockpit's cache
  (since 12-05 TeamWatch reads it from the cockpit found by `objects.hudCockpit`: 0/1 side 0, 2/3 side 1); it agrees with the
  fighters' tag-out flag +0x1ACC going 0 to 1 (tags profile, f1: 23 and 23): the old "2 tags in a mirror battle" was
  the bot's few successful tags, not a wrong reader. Cross Art: LabBot::Next takes each side's forward (the point
  fighter's +0x1A90: 1 facing left), the meter moves use it; with it the crossarts profile's p19 battle gave AssaultStart
  2 (14 before: a backwards Cross Art is qcb qcb + MP+MK, a Cross Assault) and move kind 0x100 19 times; the supers
  profile gives move 0x40 31 times and no 0x100. So **tally/move 0x100 is the Cross Art and 0x40 the Super Art** (0x80
  never seen; not 0x80/0x100 as guessed). Round end kinds (time state +0x4D8, now counted for the match's last round too,
  and the result as `match draw` / `match won by side N`): 1 KO (a floor change follows), 2 double KO
  (RoundDoubleKODemo), 10 time over (3/30 rules: equal life in the idle runs, then MatchDrawDemo; one side ahead in the
  standard runs), 4, 5 and 9 rarer (Pandora and KO-timing runs; unnamed).
- **The effects save, timed apart (9b823231), and a cut that was wrong (c52d8b53 -> 6d6a22dd).** Parts per save (laptop,
  Proton, load 5-12): books 0.005, links 0.20-0.25, traces 0.02, pools 0.03 of 0.26-0.31 ms: the links searched every
  object's component vector twice per save. c52d8b53 read the link through the component the object's +0x60 names; that
  is the object's **SettingComponent** (Vfx::Impl::Actor::vf3, S 0x87E330, finds it by type 0x11CCD54), and the factory
  (S 0xB13990) gives each pooled object a separate ParticleVisualComponent (S 0x8701C0) or TraceVisualComponent (S
  0x86F1A0) that owns the link: no link was saved, and five laptop sets at depth 4-8 and one desktop N = 2 set stopped
  on Vfx containers (the unit test's fake had the particle visual at +0x60: it now has a separate SettingComponent).
  6d6a22dd searches an object's particle or trace visual the first time the object is met in a battle and keeps it.
  Proof on the desktop: the failing g-n2-uwz-pandora and g-r8-msr-supers battles, three matches each, 0 mismatches. Every
  run on c12966ad is discounted (re-queued). **Depth 8 on the desktop alone** (MSR supers full gauge, one copy, the same
  battle twice): t1 (c12966ad, links not saved: a floor, not a measure) frame median 1.12 / p99 7.12 ms, without the
  lab's hashes 1.03 / 6.29, worst fight frames 12.65 / 11.39 ms without hashes; t2 (0352b6ce, the fix) median 1.16 /
  p99 7.33, without hashes 1.07 / 6.52, worst 16.09 ms (14.27 without hashes) at frame 5183: nine game updates 10.82 ms
  (8.5 in t1 at the same frames: the desktop's own load), mementos 0.92, effects 1.14 (links 0.64, traces 0.14, pools
  0.30), restores 0.70, hash 1.82. So median and p99 hold with a wide margin; the worst KO slow-motion frame is the
  game's own nine updates plus about 3.4 ms of ours, and holds 12 ms only when the machine is quiet: **no margin there**.
- **Integrator's review items done:** the SessionGame pass-through (0d241859: GameBattle owns the save watch),
  StartSession's side before validation (fc832830), BattleSound::Sync's test-only confirmed mode (4ece5341).
- **State coverage table (a5073897):** rebuilt, MISSING 0, check_coverage.py in ctest (EMBER_STATE_COVERAGE.md).
- **Run scripts:** two desktop copies sat at the main menu for 20 minutes (the Versus command waited 1 s for "shell:
  shown", which came late after a stalled costume pass). The command now waits for the shell, and a watchdog ends a run
  INCOMPLETE when no game process starts in 10 min, no main menu comes 5 min after it, no battle binds 3 min after the
  menu, or no lab line comes for 3 min.
- **Not done:** the K.O. banner (below), BattleEffects' lock and thread_local, R19's two seed writers, the lab switches'
  five readers, the SaveWatch chain's statics, the Ecb +0xA0 floats, pre-touching the first save (its 5.8-7.0 ms is at
  the battle's frame 0, the intro: not a fight frame).

### 2026-12-04 (tenth engineer), 66e2b7ad..62260fdf: R2 green, the K.O. banner closed, the depth-8 cost, the review items

Machines. The laptop was held for the SF4 1.7.2 tournament hotfix until ~10:00 local: its rigs were reinstalled with
0352b6ce (= 6d6a22dd, the desktop's hashes); before Kate's reboot (08:39 local) its games ran on the AMD iGPU (the NVIDIA
driver/library mismatch: `libvulkan_radeon` only in the process's maps, 33-37 ms frames), after it on the RTX 3060
(`libGLX_nvidia.so.580.196.07`, 900-frame windows p50/p99 16.7 ms). No run of ours ran on the iGPU. The desktop queue ran
the R2 fill on 0352b6ce; the session's code was built once the holds lifted (laptop, 53/53 core tests: 6f39db91 for
62260fdf) and the R2 runs after 10:20 local (`[new-build]` in the laptop's results) and n-n2-uwz-items, k0-k3 and t3 ran
on it. The laptop scripts now stop a run within 2 s of `/mnt/games/sf4-publish/HOLD-ctest-now` (INCOMPLETE "laptop held
for SF4 ctest") or of `~/sf4/scratch/sfxt/lab-queue/end-runs`, cap the laptop at MAX_GAMES copies and tag result headers
(TAG=); the desktop run script no longer takes its queue slot down when a game wrote no log (two slots died so at 10:0x;
their two lines were run again); `sfxt-lab-r2.py` takes `--prefix` and a per-file discount window.

- **The K.O. banner: NOT a defect (closed).** The banner is the HUD announcer, Battle::HUD::Announce::Detail::Actor (not
  HUD::Notice, the combo and notice counters): the Finish scene's first state (S 0xB74220, which Finish::vf2 schedules
  with a 1.0 s wait) calls S 0xB4EB40(2), which calls the actor's slot 11, RequestToPlay (S 0xBA8FA0 / C 0xBA4380, the Flash
  call on _root); slot 13 (S 0xBA8C20 / C 0xBA4000) is its Reset, sent at BattleStart and RoundStart. Every announcer
  request (round calls, Fight, K.O., Time Over) comes from the round flow's scenes, on frames that ignore the inputs, which
  no load targets: no replay ever asks for an announcement. Proof (6f39db91's forerunner with the request hooked, 66e2b7ad;
  laptop, MSR, supers, 1 round, battle seed 92019201): the depth-8 synctest across the K.O., also with everyframe checks,
  counted "played 3, replays absorbed 0"; the battle's frames streamed by battle frame (SFXT_LAB_STREAM, 97252ae8), depth 8
  against the reference run over the 232 frames around the K.O.: mean difference p50 0.12, p99 1.12, max 1.15 grey levels.
  The movie then plays on its own clock, so two copies whose pacing differs (time sync, stalls) show the same battle frame
  at different banner phases, each smooth on its own screen: presentation by design, as SF4's HUD animations behave. The
  follower written for it first (66e2b7ad, fe741c51) never acted and is gone (62260fdf); the integrator's picture compares
  expect the banner window to differ (EMBER_NETPLAY_RUNS.md, tools/frame-pair.py).
- **Depth-8 cost.** TraceState saves only the run records on the pools' two lists (2466ef1f; a record off both lists is
  zero by the game's own rule, S 0x5874F0 / 0x586AB0) and VfxEffectLinks keeps each slot's owner beside its container's
  slot (6d5384f1, was 4,096 hash lookups a save). t3 (desktop alone, 6f39db91, MSR supers full gauge, the battle of t2,
  5,360 frames): frame median 1.12 / p99 6.96 / max 17.26 ms, without the lab's hashes (the product configuration) 1.03 /
  6.14 / 16.36 (t2: 1.07 / 6.52 / 14.27). One frame passed 12 ms: frame 1439, the game's own update 15.14 ms and ours 1.12
  (mementos 0.45, extras 0.12, effects 0.38 of which links 0.19 and pools 0.16, restores 0.17); every other 600-frame
  window's worst was at most 8.0 ms, the KO slow-motion frame (t2's 16.09 ms at 5183, ours 3.2 then) included. So against
  the 16.7 ms frame: every frame inside it in the product configuration; against our 12 ms target: all but one frame,
  which the game's own work alone (15.1 ms) puts past it.
- **Review items.** BattleEffects has no lock and no thread_local (0a50a623, fe741c51): the job scheduler is required where
  the address table is chosen (BattleStack), SimFrame's worker switch is a reference, and every hook asks Driven(), which
  names the update in progress only on the battle's thread. R19 has one writer, VersusLaunch (90840591): the MatchStart
  hook reads the base and the battle's end line prints `seed base`; lab battles keep the developer launch's base
  (SFXT_FORCE_SEED, default 5eed0000), their battle seed drives the sim, effect and stage streams. Every developer switch
  of a lab build has one parser (29151ef6, fe741c51: DevSwitches inside LabOptions). What a lab build lends a room's match
  has one owner (d221f7f6: NetplayLab; no function statics). From the integrator's review: the netplay bot is told when a
  battle begins (11fb634c: PadSource::BeginBattle from NetplayBattle) and SoundStubs' released and parked sounds are one
  list with a typed state (7de6e3db, 1815ee5e); both with unit tests, proven by n-n2-uwz-items and the `[new-build]` runs.
- **Coverage.** Two reviewed ranges carry static proofs (47b6d216): Chara::Detail::StatusComponent +0x18..+0x20 (made
  again at the start of every update) and Detail::System +0x0 (written by ~System only); 60 words still rest on the
  synctest. Action::AttackHolder/HitHolder +0x14 (the per-attack limit mask slot 4 reads) was looked at and left: whether
  the fighter's record reaches it through its component table is the audit's limit 1.
- **The Ecb +0xA0 floats: measured, not proven.** x-n2-msr-supers-x1 (0352b6ce, desktop, N = 2, one battle): the pools'
  digest differed after 183 of 1,796 replays, every time in Ecb words +0xA0..+0xA8 only, while the fighters' poses
  differed after 3,896 saves (fighter #0 from memento +0x10F0, up to 0.0016; #2 up to 0.00004): a replay reproduces the
  pose only to float noise. Likeliest cause, untested: Chara::Detail::SightControlComponent +0xB0..+0xD8 (the head's
  look-at, written and read by its slot 3 alone, in no memento), so a replay computes the head bones from the look-at the
  first play left; a presentation region for it (not hashed) and an x1 run showing `fighter poses after 0` would settle it.

### 2026-12-04 (eleventh engineer), ad52c1d4..: the projectile's hit entries, vector contents between machines

`ember/integration` 9e3e9b71 merged first (a fast-forward). Builds on the laptop's lab tree (library d4f81ac1a, the
product's); runs on the laptop rigs (Proton) and the desktop lab rig.

- **The stop (found by the 2v2 engineer): HFP/0, Rolento/Poison v Law/Bryan, tags bot 722, battle seed f2000722,
  `SFXT_SYNCTEST=8,722`: frame 3129 at depth 5 (the 2v2 battle at 2280 at depth 7).** Reproduced on 9e3e9b71 (r1-hfp-repro,
  same frame and depth). The synctest's "vectors #0: +0x88, +0x25C, +0x300" are positions in the vectors part
  (`tools/vector-contents.py` decodes it): +0x88 is the hash in the digest table's ninth row, the vector at memento
  +0x380 (0xA0 bytes, two 0x50-byte entries); +0x300 is that vector's entry 1 +0x3C, 0x639755FF first and 0x63975577
  replayed; +0x25C is the same word in the attack vector (+0x174) entry 2, already masked. The vector at +0x380 is the
  projectile Action component's HitHolder (the fighter's +0x1EA0, 0x20C after the attack vector in both mementos); +0x3C is
  the second of the four words of the entry's embedded Collision::RectangleCollision. The fighter's copy had that
  rectangle masked since 12-03, the projectile's never: a0ae523d's narrowing did not touch it.
- **Cause, from the corpus.** The rectangle is the entry's box in the world: S 0x88CD60 (attack) and S 0x88B810 (hit) write
  it for every entry the holder's category lists name, from the box floats and the actor's position, each update; the
  collision code reads it only through those lists (S 0x8CDAF0, 0x8CD760, 0x8CEA70). A new entry is built on the stack with
  the four words unwritten (S 0x496740, S 0x496A10), so an entry no list names carries stack bytes, which a replay's stack
  does not repeat: the projectile's new attack entry held the same three stack words one word along. Not state.
- **Fix (ad52c1d4).** HashMasks `ActionHolders(attack vector)`: the attack, hit and body vectors of both classes, the
  embedded collision masked in each entry (since the Peers work below, its vftable too: an image pointer). The
  projectile's hit and body vectors gained the mask.
- **Proof (Proton laptop and desktop, HFP All floors, rules 3/60), every run whole matches, 0 mismatches:**

| Run | Where | Picks | Bot, schedule | Battles | Frames compared |
|---|---|---|---|---|---|
| f1-hfp-seeds | Proton | RLN,PSN v LAW,BRY | tags 722, `8,722` (the stop's seeds; x1 on) | 1 (to the result at 12304: floor change, time over, tags) | 11,792 |
| f2-hfp-r8m | Proton | RLN,PSN v LAW,BRY | tags 7222, random 1..8 + mispredict | 3 | 29,636 |
| f3-hfp-r8m-b | Proton | RLN,BRY v PSN,LAW | fireballs 7332, random 1..8 + mispredict | 2 | 9,174 |
| d1-hfp-r8m-c | desktop | LAW,PSN v BRY,RLN | tags 7442, random 1..8 + mispredict | 2 | 16,925 |
| d2-hfp-n8 | desktop | RLN,PSN v LAW,BRY | supers 7552, N = 8 | 2 | 14,970 |
| f4-hfp-r8m-peers | Proton | PSN,LAW v RLN,BRY | throws 7662, random 1..8 + mispredict (the Peers build) | 2 | 18,692 |

- **Vector contents between machines (the second commit).** Contents were hashed in the Local scope only, so the
  checkpoints never compared them (a blind spot like the camera's). Each HashedVector now carries element MaskGroups
  scoped as an entry's are, and GameplayHash reads contents in both scopes. Which element words are per-machine came from
  pairs, not guesses: a camcross pair (projectiles, supers, nine frames dumped) and laptop pairs of the same battle dumped
  where the first Peers builds differed. Per-machine: the holders' collision vftable (0x0101F80C on the desktop, 0x00E2F80C
  under Proton) and these vectors of heap pointers: fighter +0x1D2C, +0x1D3C, +0x1D4C, +0x1D6C, +0x1F34, +0x1F44, +0x1F54,
  +0x2008, +0x205C, +0x206C, the first word of +0x2564's 12-byte records; projectile +0x20C, +0x21C, +0x24C, +0x414,
  +0x424, +0x4E8; the coordinators' +0x4 (and the fighter coordinator's +0x14). Those count only their length between
  peers. Since 2026-12-04 every Action holder category list counts only its length too, as its constructor lays it out (an
  `Unseen` list split real matches: EMBER_DETERMINISM.md section 10). A dump keeps what the hash read (Peers: no pointers).
  Proof: EMBER_DETERMINISM.md section 9.

### Coverage table (R2's coverage rule: a depth set is green only when every row reached its count)

| Situation | Source in the coverage line | Reached (ninth engineer's sets, trusted builds) |
|---|---|---|
| Rounds, round end by KO, match end | flow RoundStart, Finish, RoundResultDemo, MatchResultDemo; `round end kind 1`; `match won by side N` | every set |
| Time over | `round end kind 10` (time state +0x4D8; 3/30 rules) | every set (5-13) |
| Double KO, draw | flow RoundDoubleKODemo, `round end kind 2`; `match draw` (the result) | every set (mirror: 3 each) |
| Stage transition (floor change) | flow FloorChangeDemo | every set (4-12) |
| Pandora | tallies `PandoraStart` | every set |
| Cross Assault | tallies `AssaultStart`, `assault entry` | every set (9-43) |
| Tags | `tag side N` (the cockpit's point index, TeamWatch) | every set (25-88 a side) |
| Super Arts / Cross Arts | tallies `attack 0x40` (Super Art: supers profile) / `attack 0x100` (Cross Art: crossarts profile, facing-aimed) | every set |
| Gems | tallies `gem`, `gem other` | N = 1 (39); the gems runs of the other sets are re-queued |
| Throws and techs | tallies `recoveries`, `attack 0x2` | every set |
| Bounces, combos | signal BOUND_S, COMBO | every set |
| Projectiles | fireballs profile | every set |
| Guests, items, Tekken, mirrors | picks WHC,BLC; CDY,BLR,PCM,MGM; KAZ,NIN,HEI,KIN; RYU,KEN,RYU,KEN | every set |

### R2 table (tenth engineer: trusted builds only, frames compared over distinct battles, All floors)

`sfxt-lab-r2.py --prefix g-,p-,x-,n-` over the desktop's results (runs ended 07:39-08:00 local discounted: c12966ad) and
the laptop's (07:39-08:38 discounted), 12-04 ~10:40 local. Builds 0352b6ce and 6f39db91 (`[new-build]`, n-n2-uwz-items).

| Set | Frames compared | Battles | Mismatches | Stages | Green? |
|---|---|---|---|---|---|
| N = 1 | 241,964 | 17 | 0 | ELV, HFP, JUR, UWZ | **yes** |
| N = 2 | 200,617 | 24 | 0 | ELV, HFP, JUR, MSR, UWZ | **yes** |
| N = 4 | 179,290 | 23 | 0 | ELV, HFP, JUR, MSR, UWZ | **yes** |
| N = 8 | 235,252 | 30 | 0 | DET, ELV, HFP, JUR, MSR, UWZ | **yes** |
| random 1..8 | 282,172 | 35 | 0 | DET, ELV, HFP, JUR, MSR, UWZ | **yes** |
| random 1..8 + mispredict | 308,531 | 43 | 0 | DET, ELV, HFP, JUR, MSR, UWZ | **yes** |

Every set has every coverage row non-zero: tags (both sides), Cross Art (attack 0x100), Super Art (0x40), Cross Assault,
Pandora, gems, throws (0x2) and techs, floor changes, double KO, time over (round end kind 10) and draws (`match draw`),
with items (CDY, BLR, PCM, MGM), guests (WHC, BLC), the Tekken side and mirror teams among the picks. N = 1's count is
lower than the ninth engineer's (290,326) only because this filter keeps the g- runs alone of the morning's.

**Where it stands and the exact next step (tenth engineer, 2026-12-04 ~15:40 UTC).** R2's synctest volume is GREEN for
every depth set (table above), on the build before this session's changes and on 6f39db91 (them all). The K.O. banner is
closed as presentation by design. Depth 8: every frame inside 16.7 ms in the product configuration, all but one game-side
frame inside 12 ms. Next, in order: (1) the R2 timing rule on the laptop's RTX 3060 alone (t3's battle, Proton) for the
Proton figure; (2) the pose noise above (SightControlComponent's look-at as a presentation region, then an x1 run); (3)
AttackHolder/HitHolder +0x14 (a lab run that dumps the word across a restore, or the fighter record's component walk);
(4) the 60 coverage words that rest on the synctest, as cheap static proofs allow; (5) round end kinds 3-9 named.

**(Superseded) the ninth engineer's next step (2026-12-04 ~13:15 UTC).** E14 is fixed (668ce87f: the Vfx
visual's events gate and time scale go back with every restore); the R2 fill restarted on the fixed build and every
required coverage row now has a reader that works (tags from the cockpit, Cross Art aimed by facing and counted as
0x100, time over as round end kind 10, draws as `match draw`, double KOs). Depth 8: median 1.1 ms and p99 6.5 ms
without the lab's hashes on the desktop alone; the worst KO slow-motion frame is the game's nine updates (8.5-10.8 ms)
plus about 3.4 ms of ours: inside 12 ms only on a quiet machine. A save-cost cut lands only with an N = 8 and a random set
passing (c52d8b53 did not: it saved no links). The desktop queue runs unattended (three slots; `D:\sfxt-test\lab\queue.stop` to stop them after their runs;
each run ends itself INCOMPLETE if it stalls); the laptop queue is stopped (the laptop was yielded to another session:
check `ssh laptop 'pgrep -af "ninja|clang|cmake|lld-link|cl.exe|cargo|rustc" | head'` and the load before using it).
Next, in order:
(1) Finish the fill: the desktop queue's remaining lines (N = 8, random 1..8 and mispredict sets need the most battles);
recompute the R2 table with `sfxt-lab-r2.py` over the `g-` runs only (both machines' results files; the older runs were
on builds with E14) and confirm every set's coverage rows (tags, Cross Art 0x100, Super Art 0x40, time over kind 10,
double KO, match draw, floor change, Pandora, Cross Assault, gems, throws, bounces) and E15 (a mirror set's double KO
followed by further rounds) at every depth.
(2) The K.O. banner (HUD::Notice::Detail::Actor; its vftable is set by the Community constructor C 0x837BC0; no memento; updates in every simulated
update): decide between making its update live-only (PresentationActors: a banner already showing then advances once
per displayed frame; a KO first met in a replay starts its banner up to d frames late) and saving its state as a gap
region (the actor's few words plus the components that animate the banner; deterministic on both copies). The
integrator's grab pair (t1-ko-banner-f3005) is the test: equal banner phase on both copies after rollbacks.
(3) Review items left: BattleEffects' lock_ and thread_local (SimFrame clears the scheduler's worker switch for every
update the core drives, so the reclaim hooks run on the game thread then; outside a driven update they must pass
through untouched; make jobs.scheduler required at Bind and assert the thread), R19 (MatchSeedDetour and VersusLaunch
both write Setting +0x70: keep one writer), the lab switches read in five places (LabOptions, NetplayRecord,
PresentProbe, DevFault, the sidecar's SFXT_NETPLAY_BOT) into LabOptions, the SaveWatch chain's function statics.
(4) Smaller: the Ecb +0xA0..+0xAC floats in the pool digest, TraceState's whole-records copy per save (0.3-0.45 ms of
the worst depth-8 frame: copy the live runs' records only), round end kinds 4, 5, 9.

**(Superseded) the eighth engineer's next step (2026-12-04 ~10:45 UTC).** All floors is on in the lab and
every multi-floor battle changes floor; about 1.08 million frames compared over ~110 distinct battles (desktop and
Proton), with Cross Assault, Pandora, Super Arts, gems, double KO and floor changes reached. E15 (every load across a
scene change after a double KO failed) is fixed and proven at N = 1. E14 is the one open sync defect and it stops
every set that reaches a super freeze. Queues keep running unattended (desktop 3 slots, laptop rigs lab/lab2/lab3;
`touch D:\sfxt-test\lab\queue.stop` / `~/sf4/scratch/sfxt/lab-queue/queue.stop` to stop them after their runs).
Next, in order:
(1) E14: find who asks for the 12 aura spawns in the first play of the freeze's first update (d2 = c1 battle 2 as
battle 1: `SFXT_LAB_BOT=assault,2654435970 SFXT_LAB_SEED=5f3779ba SFXT_LAB_GAUGE=full SFXT_SYNCTEST=2
SFXT_LAB_TRACE=2795-2796`, desktop, 2 minutes). The spawn callers in the trace come out empty: RtlCaptureStackBackTrace
needs frame pointers the game does not keep; use the sound module's stack scan (BattleSound::NoteCaller's path) in
EffectTrace::Callers. Then save/restore the gating state (suspects: the stage's live-only Lua spawning into a hashed
container, Vfx SignalComponent's duplicate filter at Manager +0x14, a BlackOut-freeze word on the requester). Prove
with d2, a8 (JUR random+mispredict) and p19 (Proton N = 1).
(2) The tag reader: +0x1ACC counts only some tag-ins (2 in a mirror battle with a raw tag every 5 s). Find the point
marker (Team actor or each fighter's state id: ring out 17 vs active) and count tag-ins by kind.
(3) Cross Art (0x80 never): give the crossarts profile the fighter's facing (the bot is side-blind: half its Cross
Arts come out as qcb, a Cross Assault) or make it press both directions in turn; time over and draw: the idle runs
(e2, q8) and `round end kind K` say which kind is time over; a draw needs a time over with equal life (idle mirror).
(4) Then refill N = 1, N = 2 and random + mispredict past 100,000 with 0 mismatches, and keep every set's coverage
rows non-zero.
(5) Depth-8 time with margin: time BattleEffects::Save's four parts apart (books, links, traces, pools) in the lab
clock, cut the largest (VfxEffectLinks walks every container's owners and components each save); measure Proton alone.
(6) The K.O. banner (HUD::Notice::Detail::Actor, no memento), the integrator's review items left for the core
([7] BattleEffects lock_/thread_local, [6] R19 MatchSeedDetour's second writer, [5] SessionGame pass-through,
NetplayBattle::StartSession's index before validation, BattleSound::Sync's confirmed mode, one lab-switch parser,
the SaveWatch chain's function statics), the Ecb +0xA0 floats, pre-touching the first save.

**(Superseded) the seventh engineer's next step (seventh engineer, 2026-12-04 ~09:30 UTC).** The depth 2+ stop is fixed
(trails and cancel requests) and so are the sound restarts and losses (E13). Every depth set ran whole matches with 0
mismatches on the desktop and under Proton: N = 1, 2, 4, 8, random 1..8, mispredict, and the two machines play the same
battle frame for frame. Checked frames so far over DISTINCT battles only (frames compared, whole matches, 0
mismatches each; a rematch replayed the same battle until 62d85793, so those sets count once): N = 1 about 26,700 (UWZ
pandora 11, MSR fireballs 2); N = 2 about 49,600 (MSR standard 3, UWZ pandora 5, UWZ pandora 11, MSR supers 9); N = 4
about 33,000 (JUR corner 7, MSR assault 6, UWZ standard 21 and its second battle); N = 8 about 17,400 (MSR supers 3,
MSR throws 8); random 1..8 with and without mispredict about 34,000 (UWZ tags 4 twice with two schedules, JUR pandora
5). Stages so far: MSR, UWZ, JUR (ELV running under Proton: p6). Far from 100,000 per set, and the coverage rows below
still have zeros (AssaultStart, gems, tags). Since 62d85793 battle n of a run plays the run's seeds moved on by n - 1
steps, so MATCHES=3 gives three distinct battles.
Next, in order:
(1) Fill the depth sets toward 100,000 checked frames each, unattended: desktop `sfxt-lab-run.ps1 run <name> 3600
INSTANCE=3 MATCHES=3 ...` (one copy while the determinism lane runs two; three when it does not), laptop `nohup setsid
~/sf4/bin/sfxt-lab-run.sh run <name> 3600 MATCHES=3 ...` (the Linux script now takes the shell's next Versus by
command.txt, as the Windows one does). Rotate stages (MSR, UWZ, JUR, ELV, a fourth such as HFP), profiles (standard,
fireballs, throws, corner, pandora, tags) and the items and guest teams (`PICKS=CDY,BLR,PCM,MGM`, quoted), Tekken side
(`PICKS=KAZ,...`) and mirrors; long rounds for time-over (`idle`).
(2) Coverage zeros are BOT defects first: Cross Assault (the assault profile triggered none: check its input, qcb +
MP+MK, and its condition, both bars?), gems (no set has one: equip a gem loadout in the lab's launch and make a profile
activate them), Super/Cross Arts
(which `attack 0x..` word is a super is unconfirmed; the supers/crossarts profiles showed no 0x80/0x100), tags (no
source: the point fighter is not in Team::Detail::Actor's first 0x70 bytes and HudResync's change hook never fired in a
lab battle; next candidates: the Analysis director's "Change" handling, S 0x82EDF0, or the time state's team record),
time-over, double KO, floor changes (merge `ember/integration` 38d59c8e or later for "All floors"; the everyframe mode
proves a restore across a scene change is refused by type, and in-Fight inputs-ignored frames can be restored with it).
(3) Depth 8 time: 12.3-12.6 ms frames on the desktop are 11.4-11.7 ms without the lab's per-frame hashes; the effects
step (0.6-0.8 ms per depth-8 frame) is the next to cut: VfxEffectLinks walks every container's owner array and every
object's components at each save, and TraceState copies the 100 KiB of run records each save.
(4) The K.O. banner phase differs between two copies (integrator t1): HUD::Notice::Detail::Actor has no memento and
updates in every replayed update; its handler (vf0_o72, S 0x83EB40) may not restart a showing banner, so replays that
begin after the KO advance it again. Confirm with a grab pair, then save its state (a gap region) or make it follow the
confirmed frame.
(5) The Ecb +0xA0..+0xAC pool-digest difference, the desktop missing-spark question and Kate's picture pairs, the owed
review findings, pre-touching the first save: not started this session.

**(Superseded) the sixth engineer's next step, 2026-12-04 ~07:00 UTC.** N = 1 is clean through whole
matches on MSR/0 and UWZ/0 (two matches in one process each: 32,584 checked frames, 0 mismatches; 15,079 more with the corner
and standard profiles), with 0 orphans after replays, 0 stage conflicts, Vfx counts equal after every replay and the pool
peak at the no-load level. Depth 2 and deeper stop on one class (above). Next, in order: (1) the depth-2 stop: run h2-msr-std-n2
again with SFXT_LAB_TRACE around the stop frame (1110-1122) and the x1 lines, find the object in Container #6 slot 0 (its
class: the census's vftable line) and which update ticks its +0x12 in the first play and not in the replay; then N = 2, 4, 8,
random, mispredict. (2) Coverage: name the Match director tally words with one run per targeted profile (pandora at UWZ with
three rounds, assault, tags, throws, idle for time over), find what triggers FloorChangeDemo (other floors or stages: MSR/1,
HFP; the forced floor may block it), and make each depth set's table rows non-zero (longer rounds: 99 s, 3-5 rounds). (3) Floor changes: FloorChangeDemo comes only from Flow::Main::RoundOver::vf5 (S 0x835CA0) after a round that does not
end the match, when S 0xBB4FC0 holds: round-end kind +0x4D8 not 0/2/10, +0xB0 != 0, floor +0xA8 + 1 < the stage's floors (the
determinism lane's corpus reading). g1-msr-corner's round 1 (a KO, floor 0 of 3) went to RoundResultDemo: our forced launch
may clear +0xB0 (a product defect if so). Log +0xA8/+0xB0/+0x4D8 at each Finish on our launch and on a Versus entered
through the game's menus, find the writer of +0xB0, tell the integrator the field. (4) The
Ecb +0xA0..+0xAC floats (the pool digest's last difference): log the values once to prove they are a bone-attached position.
(5) The desktop missing-spark question, the picture pairs for Kate, Proton at scale, the items/Tekken/guest discovery: not
started. (6) Owed: the review findings left (BattleEffects' stage-effect hooks only count; LiveOnlyEntries and the stage shims into
their own module; VfxEffectLinks drops past 32 x 128 silently and reads memory beside GameMemory; one FrameRing for the four
16-frame stores; one vector-triple rule for GameplayHash, VectorAudit and VfxContainer; ReplayAudit's pose range copied
from HashMasks; HashPartSink's three callbacks; the hold's two tables; three effects reporters), coverage audit items 2-4,
the field-crash question, raw-word extras that hold pointers, BlackOut's deque elements, the first save (5.8-6.7 ms once, inside 12 ms).

**(Superseded) the fifth engineer's next step, 2026-12-04 ~04:30 UTC.** The effect leak (links), the camera
(E12, hashed in Local), the group records and the stage's effects are fixed and committed; the first three are proven in the
synctest and the first two in two-copy netplay by the integrator. Next, in order: (1) the full-match proof of 77062e65 on
the desktop when it has 8 GB free (MSR/0, UWZ/0 with MATCHES=2, the items set; INSTANCE=3/4; expect `the stage in the way 0`
or few, no Vfx alive-byte stop, ReplayAudit `their counts after 0`, the after-battle live count flat across matches); if
conflicts are common, steer the stage's allocations to slots free in every saved frame (reorder the free region before a
LiveOnlyEntries scope). (2) Proton s1-msr's stop at 1048: find which fighter vector (the state dump in the laptop rig's
data folder, `state-1048-*`), mask its pointer words per element in Local or exclude it with a reason. (3) The R2 ladder:
N = 2, 4, 8, random, mispredict, on MSR then UWZ, items, Tekken, guests, desktop and Proton. (4) The desktop missing-spark
question and the picture pairs for Kate (SFXT_GRAB on the product line), both untouched in this session. (5) Owed: the
review findings of 2026-12-04 (the reclaim pass ignores a list that does not walk and drops past 128 candidates; the vector
rule written twice in GameplayHash and VectorAudit; the inline namespace `core` in the six headers, droppable now that the
sidecar originals are gone; GiveBack's single bool; restore totals summed field by field; one FrameRing for the four
16-frame stores), coverage items 2-4, the first-save cost.

**(Superseded) the fourth engineer's next step, 2026-12-04 ~02:40 UTC.** N = 1 reaches the match end on
MSR/0 with 0 mismatches. Next, in order: (1) find why the Eva pools differ after a replay (ReplayAudit's first difference is
MSR frame 938, deterministic: the replay of 937 makes one more effect than its first play, seed c2447b9b vs fc3e754b).
Candidates in our replay mechanics: the owed kills (the first play kills inside Container::vf14 in list order, the replay
before it), the reclaim's hold answers, Eva manager state outside EffectState's copy (any manager word besides the pools,
free stacks, live list and seed). Log the Vfx spawns and Eva creations of update 937 in both plays (a lab trace on
Container::vf11 and on the EmEffect create), diff them. That fixes the alive-byte stops and effects reappearing after a
rollback. (2) Merge `ember/integration` 443764ba into `ember/game` (product code, FRaccie's netcode gone), drop the inline
namespace `core` in the six game/battle headers if nothing needs it, use `SFXT_GRAB` for picture checks (a)-(g).
(3) The orphan audit's owners (stage effects in the Lua registry, S global 0x11CC838) so `eva: orphans` can gate; the
desktop missing-spark question (60 fps cap vs uncapped, core unbound vs bound) with the determinism lane. (4) The R2 ladder:
N = 2, 4, 8, random, mispredict on MSR first (it is clean at N = 1), then ELV, UWZ, items, Tekken, guests; Proton.
(5) Coverage items 2-4 in the lab, the review findings left (hash-report callbacks, vector masks written twice, the lab
selection in Sidecar.cxx: gone on the product line, the hold's two tables, the duplicated x1 logging, BattleEffects'
presentation-actor hooks into their own module), the first-save cost (15-38 ms once: pre-touch the rings at Bind).
