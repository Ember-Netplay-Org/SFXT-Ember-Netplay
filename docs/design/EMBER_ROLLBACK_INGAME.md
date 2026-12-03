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
hud.InstallInto(hooks, a);               // game::HudResync (default-constructed: the game's cockpit)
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
