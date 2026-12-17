# Ember rollback core for SFxT: design

Status: design, 2026-12-03. No code yet. Branch `ember/rollback-core`, off `ember/port` at f0683502.

The maintainer's decision: we write our own GGPO integration to the standard of SF4 Ember and SFV Ember, and stop
inheriting the sidecar's netcode (`src/sfxt/Sidecar.cxx`: 4,904 lines, about 180 globals). FRaccie's tree is the map:
addresses, engine facts and the determinism fixes he found the hard way. It is not the structure. His repository is MIT
(`LICENSE`, "Copyright (c) 2026 FRaccie"): every file that takes over his code or tables keeps that notice (section 6).

Evidence labels used below:

- **[IDA]** read in the Steam database on 2026-12-03 for this document (private copy `steam-unpacked-b`, read-only,
  closed without saving). Community addresses next to them were ported with `tools/port_by_signature.py`.
- **[doc]** from FRaccie's RE record (`docs/design/online/*.md`) or the effects/Versus RE documents.
- **[code]** read in his source (function names, not line numbers: `ember/port` is being cut down right now).
- **[log]** a measurement he logged.
- **not verified**: nobody has shown it. Each one has an open question in section 9.

Addresses: **S** = Steam (unpacked 662b50cd), **C** = Community Fix v1.1/v1.2 (fc1d9604 / 13d70093), both at base
0x400000. Offsets are bytes. "Slot n" is a vftable index; "+0xNN" a byte offset (BATTLE_INPUT.md's "vf124" is byte
offset 124, slot 31).

Contents:

1. Summary
2. What we graft onto (brief Q1)
3. The requirements list (brief Q2)
4. Architecture (brief Q3)
5. Interfaces, file by file
6. What we take verbatim, re-implement, drop (brief Q4)
7. Verification ladder (brief Q5)
8. Work packages (brief Q6)
9. Open questions (brief Q7)
10. Address table

---

## 1. Summary

1. **The graft.** Our battles are offline Versus battles. On that path the engine gives us one rollback facility, and it
   is a good one: every battle actor and director is an `IMementoable<GameMementoKey>` with its own ring of mementos,
   recorded by object slot 6 and restored by slot 7 with a 64-bit id. **[IDA]** The ring is append-only, and a restore
   finds the newest entry with the id and **rewinds the ring's write cursor to just after it**, so the ring always holds
   one linear timeline. Offline the rings are 50 deep, online 20. So GGPO's save is "record every object under this
   frame's key", its load is "restore every object from that key", and its advance is "one call of the original
   `System::Update`". Nothing else in the engine's online rollback (the input director's mode 2, its predict-and-replay,
   the native resimulation at accessor +124) exists on the offline path, and we use none of it.
2. **The memento id is not a free choice.** **[IDA]** The Vfx container's restore kills every Vfx object whose spawn id
   is greater than the id's **high** word, and spawn ids come from the battle accessor's clock. The sidecar records under
   `{frame, 0}`, so every restore compares against 0. That kills every Vfx object spawned after the battle's start on every
   rollback, or none, depending on what the clock reads (**not verified**, open question X1). Our frame key is
   `{lo = GGPO frame, hi = the engine's spawn clock at the save}`: unique per frame, and the born-after rule works as the
   engine meant it. **Resolved by B2: `hi` = the spawn clock read after the update, minus one** (section 2.2, "As
   built").
3. **The gap list.** The sidecar's "extras" are 11 regions the mementos miss. We keep 10 of them, typed and in
   preallocated slots, and drop the replay recorder, which an offline Versus never runs (section 2.4).
4. **66 requirements** come out of FRaccie's docs and his 120 rollback-related commits (section 3): 30 kept as they are,
   12 absorbed by structure (one simulation path, ignored inputs, typed save slots, the library's session pieces), 6
   dropped as online-only or superseded, 17 redone better, 1 still open (the object coverage audit).
5. **The five riskiest:** the frame key's spawn clock (R13), the state no memento and no extra covers yet (R65), effects
   pool restore under a second Eva thread (R41), raw restores of pointer-bearing regions (R2-R4, R10), and GGPO from
   battle frame 0 through the intro with ignored inputs (R33, R34).
6. **Architecture.** Four layers plus a developer-only `lab/`, as SFV: `game/` (typed engine access, no library), `netplay/` (game-agnostic GGPO
   session over a `BattleGame` seam, library `common/` only), `battle/` (SFxT's `BattleGame` and the one-battle state
   machine), `ember/` (the only code that includes library `ui/`, `session/`, `sf4e/`). Every file under 1,000 lines,
   most under 400.
7. **Pacing** is SF4's two-way rift pacing. **[IDA]** SFxT's limiter (S 0x56C380 / C 0x56BEF0) spins until
   `lastExit + period`, so a shortened period is honoured; the late-frame catch-up only triggers past 1 % over the period,
   which `ShiftedPeriodMs` already avoids.
8. **Verification** runs on one Linux laptop: unit tests with a mock fighter, an in-game synctest without debug
   registers, two copies on loopback, an impaired link from GGPO's own `ggpo.network.delay` / `ggpo.oop.percent` plus a
   user-space UDP proxy, and a pacing run. Each rung has acceptance numbers (section 7).
9. **Work** splits into 13 packages on three lanes with disjoint files (section 8). Netplay core, pacing math, the
   synctest core and the tools can start today; everything that compiles against the game waits for the `ember/port`
   re-base; the effects wiring waits for `ember/effects`.

---

## 2. What we graft onto (Q1)

### 2.1 Offline Versus versus the online director

| Engine facility | Offline Versus | Online battle only | We use |
|---|---|---|---|
| Per-object mementos: actor/director slot 6 record, slot 7 restore, `MementoId {lo, hi}` [IDA, code] | yes | | **yes: save and load** |
| `GameMementoKey` ring, lazily initialised on the first record [IDA] | 50 deep | 20 deep | yes |
| `System` object maps (actors +0x14, directors +0x1C; MSVC `std::map`) [code] | yes | | yes: the record/restore walk |
| Input director rings (4 x 0x800 x 16 B) as its memento (`Input::Detail::Director` slots 3/4 copy +0xB4, 0x20020 B) [doc] | yes (mode 1 / offline main: recorded) | skipped while mode 2 | yes, through the walk |
| Input director's 1-frame built-in lag (pads read in update n used at n+1) [doc] | yes | yes | yes: part of the deterministic sim |
| Mode 2: last-value prediction, misprediction detection (C 0x822890), native rollback request D+0x20110.. [doc] | no (`D+0x10 = 0`, never in mode 2) | yes, during Fight | **no** |
| Native replay: accessor +124 with `{key, from}` from C 0x825250 [doc, IDA] | the call site runs (OfflinePreUpdate) but the request is never raised | yes | **no** |
| Mode 1 lockstep handshake, Wait/Main states, 120-frame stall rule [doc] | no (OfflineMain) | yes | no |
| Director override (round reset C 0x823040 zeroing the remote mask, message C 0x823600 forcing mode 1) [doc] | not needed: there is no remote mask | needed there | **no** |
| Spectator `Input::Stream` and the round-2 byte at C 0x82309D [doc] | no | yes | no (GGPO spectators) |
| `Battle::ReplayIO` recorder (global C 0x11C7430) and `Replay::Director` counters [doc] | idle: an offline battle records nothing (FRaccie's lab had to start it by hand) | records | no: asserted idle at arm |
| Pause object System+0x54 (+0x14 mask, +0x18 release; KO freeze) [doc] | yes | yes | yes, as an extra |

Why we do not call the native replay (+124) even if we could reach it: it is the engine's own "restore and resimulate n
frames" for mode 2, its argument is the director's `{key, frame}` and not GGPO's frame, it would run the frames inside one
call where GGPO needs one `advance_frame` callback per frame (the library's lifecycle rule: "rollback callbacks always
replay one native update per GGPO frame"), and it was never exercised offline. Calling the battle update ourselves is the
SF4 and SFV shape and is already proven by the sidecar.

### 2.2 The memento system, concretely

**Classes that record** (`MementoTable.inc`, generated from RTTI; offset = the `IMementoable` subobject): 51 vftables.
By unit:

- Chara: `Coordinator`, `Actor` (the fighter, +0x54), `Detail::Actor`, `Detail::ActionComponent`, 12
  `UniqueControlComponent`s (one per character family), `CommandSequencer` (two), `StatusComponent`.
- Action: `Action::Component`, `Action::Actor`, `Action::Engine`, `Action::Engine::Impl`.
- Projectile: `Coordinator`, `Actor`, `Detail::Actor`, `Detail::ActionComponent`, `Detail::Manager`, `VisualComponent`.
- Items: `ItemActor`, `ItemActor_BLR_Mask`, `ItemActor_BLR_Claw`, `ItemActor_CDY_Knife`.
- Presentation: `Vfx::Impl::Actor`, `Vfx::Impl::Container`, `Vfx::PostEffectActor`, `ColorFadeComponent`,
  `Light::SourceComponent`, `BlackOut::Director`, `View::Director` (the camera).
- Directors: `Input::Detail::Director`, `Time`, `Match`, `Rank`, `Replay`, `Training`; `Team::Detail::Actor` and its
  `StatusComponent`; `AI::Detail::Actor`; `Command::Controller` (two).

About 56 objects are live in a 1v1 battle (FRaccie's lab count). The pooled Vfx actors (up to 128 per container) are not
in the maps; their state lives in the container's arena, which the container's memento copies whole [doc].

**Key layout** (`GameMementoKey`, 0x18 bytes, the same as USF4's) [IDA, S 0x47E1E0 `Initialize`]:

| Offset | Field |
|---|---|
| +0x00 | the mementoable (null until the first record) |
| +0x04 | metadata: `capacity` entries of `{u32 lo, u32 hi, void* memento}` (12 B) |
| +0x08 | capacity |
| +0x0C | the buffer (16-aligned malloc of `capacity * (size + 12)`; mementos first, metadata after) |
| +0x10 | bytes allocated (also added to the global at S 0x11CFC94) |
| +0x14 | next index (the write cursor) |

**Record** (every slot-6, e.g. S 0x8D8430 `Chara::Detail::Actor::vf6`) [IDA]:

```c
if (!key->mementoable)                       // first record of this battle object
    Initialize(key, mementoable, accessor()->online == 1 ? 20 : 50);   // accessor +0x24 (+36)
entry = &key->metadata[key->next]; entry->lo = id->lo; entry->hi = id->hi;
if (++key->next >= key->capacity) key->next = 0;
mementoable->vf3(entry->memento, id);        // record into the preconstructed memento
```

It never looks for an existing entry with the same id: a resimulated frame's save is a new entry.

**Restore** (every slot 7, e.g. S 0x8D1C40) calls `FindById` (S 0x47E2E0 / C 0x47E900) [IDA]:

```c
for (i = 1; i <= capacity; ++i) {            // newest first
    e = metadata[(next - i) mod capacity];
    if (e.hi == id.hi && e.lo == id.lo) { key->next = index(e) + 1 (mod capacity); return e.memento; }
}
return null;                                 // then mementoable->vf4(null, id): the object's own "not saved" rule
```

Consequences, all used by the design:

- The newest entry for an id wins, and the cursor rewinds to it, so the entries of the abandoned timeline are the next
  ones overwritten. The ring is always one linear history ending at the restored frame. **The sidecar's worry that
  resimulation saves "use slots too" and can evict the target is unfounded**: after a load to R the next saves overwrite
  R+1.. in place. The deepest reach GGPO can ask for is `MAX_PREDICTION_FRAMES + 1 = 9` entries back
  (`sync.h`: `MAX_PREDICTION_FRAMES 8`), well inside 50. A 20-deep ring (online only) would also do.
- An object born after R has no entry for R and gets `vf4(null)`: its own rule (a Vfx actor clears its alive word;
  others are killed by their manager's restore).
- The ring is lazily made on an object's first record, sized from the battle's online flag at that moment. Offline Versus
  is 50. We still check it per battle (`MementoStore::RingsDeepEnough` reads +0x08 of every key after the first save) and refuse
  netplay for the battle if any key is under 16. That costs nothing and turns an engine surprise into one log line.
- Something resets the keys at a round restart (FRaccie's `RingValidCount` drop, **[log]**); the next record initialises
  them again. With ignored inputs (section 4.6) no load ever targets a frame before that reset; `MementoStore::Holds`
  checks every key before each load and aborts the match instead of half-restoring.

**The id's high word is semantic** [IDA, S 0x87BAE0 `Vfx::Impl::Container::vf7`]: the container's restore kills every live
Vfx object whose spawn id (actor slot 13) is greater than `id.hi`, then copies its arena back. Spawn ids are set at spawn
(S 0x87C960, `Container::vf11`) from the battle accessor's slot 19 (+76), the accessor being the battle object every
actor reaches through its weak pointer at +0x4C. The engine's own rollback passes `{key = rounds played, frame}`, i.e. the
frame in `hi`. What slot 19 returns (a per-round frame, a per-battle frame, a replay clock) is **not verified**. Our frame
key is therefore:

```cpp
struct FrameKey { std::uint32_t lo; std::uint32_t hi; };   // == the engine's MementoId
// lo = the GGPO frame (unique along the timeline; a resim's save of the same frame replaces it as the newest)
// hi = accessor slot 19 read right after the frame's update (the clock the spawns of that update were stamped with)
//      -- superseded: hi = that reading MINUS ONE (As built, below)
```

and the save slot remembers the key it used, so a load hands the engine exactly what the save recorded.

**As built / resolved (package B2, 2026-12-03; STATUS item 1).** Read in the Steam database and confirmed in the Community
one (the same code at the Community addresses):

- **The clock.** ActorMediator slot 19 (S 0xB63B40 / C 0xB5EF20) finds the director named "Input" and returns its
  Detail::Director (Input::Director +0x54) **+0x58**, the current input frame, or -1 without one.
  `BattleSystem::SpawnClock()` reads that word directly (no call into the game).
- **Where it moves.** `System::Update` (S 0x831140 / C 0x82BF50) runs per substep: the directors' slot 9, the actors'
  slot 8 (fighters, projectiles: the hits that spawn sparks), the JobManager's pre list (System +0x2C slot 0: VfxDelete,
  VfxPre), then the directors' slot 10, where the input director's (S 0x828C10 / C 0x823A20) does `++D+0x58`. Once per
  frame after the substeps: the actors' slot 9 and the JobManager's post list (slot 1: VfxPost0/1). Before the substeps
  every update runs the directors' slot 8 and the scene flow, paused or not. The clock is 0 after RoundStart and stands
  still while a pause bit skips the substep (KO freeze; the slow-motion divider, control [13]/[14]). It is **not** in the
  input director's memento (that is the rings, +0xB4 on); it is in E1's window, so our load puts it back.
- **What a spawn carries.** Container slot 11 stamps the clock at spawn: an object spawned by update U (in its substep)
  carries the value the clock had during U, which is **the clock read after U, minus one**; the next update's spawns
  carry the value read after U.
- **What the engine itself passes.** The input director's slot 10 is also the native record: when D+0x2010C is set, in
  mode 2, or every 600 frames of a replay, it calls DirectorMediator slot 26 (S 0xB5FC30: every director's and every
  actor's slot 6) with `{lo = D+0x24 rounds played, hi = D+0x58}` **before** its increment. The native replay
  (S 0x82A440 / C 0x825250, then DirectorMediator slot 31 and slot 27) restores `{key, from}` and sets
  `D+0x58 = from + 1`. So the engine's memento "hi = f" is the state after the update whose substep clock was f, whose
  clock afterwards reads f + 1: `hi = clock after - 1`, exactly. Offline nothing records natively.
- **The rule.** `FrameKeyAfterUpdate(ggpoFrame, clock) = {ggpoFrame, clock - 1}` (`game/battle/MementoStore.hxx`).
  Container slot 7 keeps `spawn id <= (int)hi`: every object of the frames up to the saved one stays, every later one
  goes. `hi = clock` (this section's first version) keeps the next update's spawns, whose effects the pool restore then
  frees under them (EMBER_EFFECTS_ROLLBACK.md 9.1: a dangling pointer); `{frame, 0}` (the sidecar) killed everything
  spawned after the round's first frame. `memento_store_test` fails for either neighbour of the rule.
- **Where it errs, and which way.** Spawns after the increment (directors after Input in slot 10, the actors' slot 9,
  VfxPost) and spawns on a paused update carry the next stamp, so a restore to their own frame kills them: an effect
  lost, never a dangling one. Whether any happen is X1's measurement (section 9).
- **Corrections to EMBER_EFFECTS_ROLLBACK.md 8.i** (branch `ember/effects`, not edited from here): its rule
  (`slot19() - 1`) is right. Its third bullet places the clock "in the input director's own memento offline": it is not
  (the memento is the rings at +0xB4); E1 saves and restores it. Its "incremented ... after the actors' updates of that
  substep" holds, but the increment also follows the pre job list, and the post job list (VfxPost) and the actors' slot 9
  run after it in the same update: the one place the rule over-kills. This section's "accessor slot 19 (+76) through the
  Time director's +0x4C" is also corrected: slot 19 is ActorMediator's (the object at a container's +0x4C), as 8.i says.

**As built, the round restart (X3).** Not `ClearKey` (S 0x477F50: each class's slot 4, the destructors and `Initialize`).
DirectorMediator slot 16 (S 0xB60070) sets control +0x10; the next `System::Update` starts by running every actor's
(S 0x832EC0) and every director's (S 0xB61BA0) **slot 5**, which leaves each ring allocated but sets every entry's id to
{-1, -1} and the cursor to 0 (Time::Director::vf5 S 0x823FE0; skipped while battle param +60 == 2 and +64, a replay
playback). With the clock back at 0, no key from before it is held: `MementosHold` returns false and the load is
refused. GGPO never asks for one (inputs are ignored from the KO on), so a refusal there is a fault worth a log line.

**X1 in the first in-game synctest (R2 at N = 1, the lab of packages B4/C3).** Log lines, per battle:
`x1: clock F before B after A` for every update (A - B is 1 in a running substep, 0 on a paused update; anything else is
a finding), `x1: save F key {lo,hi} vfx N stamped-after K` at each save (K = live Vfx objects in every container's list
+0x87C whose spawn id (slot 13) is greater than hi: the objects a restore to F would kill although they existed; 0
expected in Fight, any other count sizes the over-kill and names where the spawn ran), `x1: restore F killed K kept M`
around `RestoreMementos` (container list sizes before and after; with `{frame, 0}` for comparison on one run), and after
each restore no live Vfx object with a spawn id above hi (the dangling case; 0 or the run fails). Plus: the first save's
`CheckMementoRings` is Ok at capacity 50, `MementosHold` never fails inside Fight, `soundActorSkipped` on every restore,
and the clock reads 0 and `MementosHold(previous key)` false right after each RoundStart.

**Cost.** Sizes known: the input director's memento is 0x20030 B (128 KiB, the largest); a fighter's about 0x2900 B;
the effects pools at most 729 KiB but typically under 100 KiB live [doc]. Not measured: the sum per save. FRaccie's lab
on the test PC: an 8-frame check (restore, 8 resimulated updates with their saves) took **4.9 ms**, so about **0.6 ms per
resimulated frame including its save** [log, BUILD_PLAN HITCH lab20]; "the CPU is not the limit (slowest frame 5-20 ms)"
on a real 4-player run [doc]. Budget for our build at 60 fps (16.7 ms):

| Part | Budget | Basis |
|---|---|---|
| One live update | 0.6 ms | lab |
| One save (mementos + extras + effects) | 0.15 ms | 128 KiB + ~150 KiB + effects live set, memcpy-bound; no allocation |
| One load | 0.25 ms | same bytes plus the container kills |
| Depth-8 rollback frame | 1 load + 9 x (update + save) = **7 ms** | leaves 9 ms for render, Present and the limiter |
| Checkpoint hash (every 30th frame, peer scope) | 0.3 ms | about 300 KiB hashed once, not twice (section 4.9) |

R2 measures every row; the acceptance is "no frame over 12 ms in a depth-8 synctest on the laptop" (section 7).

### 2.3 Save, load, advance: the mapping

All three run on the game thread, inside GGPO calls made by `RollbackSession` from the battle update detour or from the
frame-end poll. GGPO's save buffer is a pointer to one of 10 preallocated `SaveSlot`s (`MAX_PREDICTION_FRAMES + 2`);
`*len = 1`; free marks the slot unused. The engine keeps the mementos in its own rings; the slot keeps the key and the
non-memento state.

```text
save_game_state(frame) -> GameBattle::Save(slot, frame)
  1. key = {frame, SpawnClock() - 1}                       MementoStore (As built, 2.2)
  2. for every object in the System's two maps: slot 6 (key)
  3. BattleExtras::Save(slot)                             the gap list, typed regions, raw copies into the slot
  4. FlowState::Save(slot)                                scene machine words, in-Fight flag
  5. slot.simRng = SimFrame stream; BattleSound::Save(slot); HudUndo::Saved(frame) (the HUD's undo count, 4.8)
  6. EffectState::Save(frame)                             ember/effects' module, its own 16-frame ring
  7. if CheckpointLog wants this frame: hash (section 4.9)

load_game_state(slot) -> GameBattle::Load(slot)
  1. MementoStore::Holds(slot.key) over every key, else StateFailure("memento ring lost frame") -> abort
  2. FlowState::BeforeRestore(slot)                       the slot is a Fight frame (asserted); if the live scene is
                                                          not Fight, exit it, put the Fight request back, enter it
  3. for every object: slot 7 (slot.key), except the sound Actor   MementoStore, inside HudUndo::Rewind(slot.frame)
  4. BattleExtras::Restore(slot)                          live words kept per region kind
  5. FlowState::Restore(slot)
  6. SimFrame stream = slot.simRng; BattleSound::Restore(slot, frame)
  7. EffectState::Restore(frame); VfxReclaim::AfterRestore()   (effects module; its failure degrades effects, never sync)

advance_frame() -> RollbackSession: ggpo_synchronize_input, ggpo_set_inputs_ignored(game.InputsIgnored()),
                   game.Advance(pads, Resim), ggpo_advance_frame
  Advance = SimFrame::Run: x87 0x027F + MXCSR 0x1F80, sim RNG swapped in, sound stubs on, pads injected into the
            input director, ONE call of the original System::Update (the trampoline, never the detour), all put back.
```

The live frame runs the same `SimFrame::Run` with `FramePass::Live`. There is no second path: the sidecar had three
(`NetplayFrame`, `GgpoFrameStep` for the synctest, `LabFrameStep`), and two of its bugs were the paths disagreeing
(commit fdb51d7e).

### 2.4 The gap list: every extra, why the native rollback did not need it

The native rollback (online, mode 2) only ever restored frames **inside one Fight**, a few frames back, and replayed them
at once. Anything it could reach only across a scene change, or that it re-derived in its own replay, it never saved.
That is the whole pattern of the gaps.

| # | Region (offsets in the owner) | Owner | Why native did not need it / got it wrong | Ours |
|---|---|---|---|---|
| E1 | +0x10..+0x100 (pads +0x2C, used pads +0x3C, key +0x24, frames +0x58..+0x60, masks +0x4C..+0x54, mode +0x88, ready bits +0x94..) | `Input::Detail::Director` (readPads' `this`) | mode 2 keeps these live and only the rings matter; offline the press history across a resim counted a held button twice [code, 91d721df] | keep (`InputDirectorWindow`) |
| E2 | +0x1C30..+0x3704 minus live words (hit vector +0x3690..+0x36A4, +0x1C3C, +0x3690 shared_ptr); the memento key at +0x3704..+0x371C is never touched | `Chara::Detail::Actor` (fighter tail: box transforms, input history) | its replay re-derived them; a GGPO rollback that changed an input desynced at once [code, 91d721df, bb4f622c] | keep (`FighterTail`, typed live-word list from `net/FighterTail.hxx`) |
| E3 | +0x5C0..+0xEB0, keeping the Action shared_ptr at +0x8B4 live | fighter's `ActionComponent` motion controller (80 track shared_ptrs set once) | the memento only marks tracks dirty, re-sampling instead of blending: supers and tags desynced [code] | keep (`Motion`), with the lab's track-pointer check |
| E4 | +0x60..+0xA4 | every fighter and `Projectile::Detail::Actor` (actor timers) | base memento copies +0x0C..+0x50 only; projectile movement gated on +0x78 [doc, Beta 5] | keep (`ActorTimers`) |
| E5 | time state +0x1F4 (4), +0x200 (4), +0x208..+0x3CC, +0x4C8..+0x504; each team +0x40..+0x80 | `Time::Director`'s time state (slot 13 of its +0x4C owner) | a KO only happens once in a mode-2 replay window; ours can replay across it, which counted the KO twice [code] | keep (`RoundRecord`) |
| E6 | +0x10..+0x40, words [4]..[15]: restart request [4], pause mask and release [5]/[6], mediator word [7], per-update words [8]..[11], draw skip [12], slow motion [13]..[15] | System +0x54 update control | the KO freeze and the KO slow motion; native never rolled back across them [code, IDA S 0x831140; the coverage audit for [4], [7], [12]] | keep (`UpdateControl`, one region since 2026-12-03 evening; each word's reason in BattleExtras.cxx) |
| E7 | +0x1E4 (freeze latch) | `Match::Director` | same | keep (`FreezeLatch`) |
| E8 | +0x170..+0x178 (last voice handle, next event) | each fighter's voice component (C 0x4FC680 getter) | the voice chain ran outside the sim natively; ours runs it in the sim [code, 597ad9f9]. The handle is a stub's, whose serial every sound of a frame shares: a presentation actor's sound (the stage's) must take none (2026-12-03 lab, PresentationActors.hxx) | keep (`VoiceChain`) |
| E9 | every Eva `EmRandom` seed embedded in a mementoable object (vtable-checked word) | per class, found by scan | the mementos miss some (Vfx, the tag coordinator) [code] | keep (`EmbeddedSeeds`), with the vtable check of 653c1889 |
| E10 | scene machine System+0x24: state +0x20, pending +0x38, request name +0x74 (0x1C) | `Battle::Flow` | never crossed Fight natively [code] | keep, as `FlowState` (section 5.3), not as a raw region |
| E11 | ReplayIO slots, codec, `Replay::Director` +0x58..+0x68 | recorder | never recorded during its own rollback | **drop**: offline Versus records nothing; `BattleExtras::Bind` fails the arm if any slot is not idle |

Not extras but state outside every save that the design handles elsewhere: the sim RNG stream (section 4.5), the sound
stubs (`BattleSound`), the HUD's own undo count (`HudUndo`), the Eva pools (`EffectState`), the Vfx reclaim (`VfxReclaim`).

Known unsaved candidates nobody has cleared: base actor +0x50..+0x60, +0xA4..+0xB4, +0xB8, +0xBC; 18 globals written and
read in different functions; `0x1335688`, `0x133568C`, `0x1335A10`, `0x1336218` (Coordinator/Projectile) [doc,
ROLLBACK_STABILITY 3, 4b]. They are R65 and package B5's audit.

---

## 3. The requirements list (Q2)

Every determinism or presentation issue FRaccie found, from `ROLLBACK_STABILITY.md`, `BATTLE_INPUT.md`,
`EMBER_EFFECTS_ROLLBACK.md`, `EMBER_VERSUS_RE.md`, his code comments and his git log (`git log` on `ember/port`: 120 of
456 commits touch rollback, sound, HUD, seeds, items, pacing or teardown; the fix commits are named in the rows).
Verdicts:

- **KEEP**: needed, and his fix is right; it moves into our module as it is.
- **ABSORB**: needed, and our structure makes it true without a special case.
- **DROP**: online-only, or replaced by something better that is already in the design.
- **REDO**: needed, and his fix is wrong, partial or the wrong shape.
- **OPEN**: needed, not solved by anyone yet.

### 3.1 State the save must cover

| # | Symptom | Root cause | His fix | Ours |
|---|---|---|---|---|
| R1 | Two-peer desync after the first rollback that changed an input (91d721df) | input director fields outside its memento: previous pads, counters, press history | `g_padRing` in `GgpoSave` / `RestoreFrame` | KEEP as E1 `InputDirectorWindow` |
| R2 | Same commit: desync in neutral play | fighter tail (boxes, input history) past the memento | `ForEachExtra` fighter tail | KEEP as E2; region stops at +0x3704 (the memento key, [IDA]) |
| R3 | Heap corruption on a job worker, RtlFreeHeap fail-fast (bb4f622c, L1) | raw restore put back an old hit vector, freeing a buffer twice | `net::RestoreFighterTail` live words | KEEP: `FighterTail` live-word list is data, verbatim |
| R4 | Supers and tags desync | motion controller not in the memento (tracks only marked dirty) | `ForEachExtra` motion, +0x8B4 left live (R6025 on the Deck) | KEEP as E3; lab track check stays (SyncTest audit) |
| R5 | Projectile one step off (Beta 5) | actor timers +0x60..+0xA4 unsaved | `net/ActorTimers.hxx` | KEEP as E4 |
| R6 | KO counted twice after a rollback across it | time state round data and team counters past the memento | `ForEachExtra` time state | KEEP as E5 |
| R7 | KO freeze never ends / ends at once after a rollback | pause masks and the Match director's freeze latch unsaved | `ForEachExtra` pause object and latch | KEEP as E6, E7 |
| R8 | Fight scene stuck in Finish after a rollback across KO | scene machine state, pending switch and request name unsaved | `ReturnToFight`, `g_requestRing`, `g_fightRequest` | REDO as typed `FlowState`: restore targets are always Fight frames (R34), asserted; one exit/enter rule instead of three rings |
| R9 | Voice chain skipped after a rollback (597ad9f9) | voice component +0x170..+0x178 unsaved | `ForEachExtra` voice | KEEP as E8 |
| R10 | Crash SFTK+0x148D25 (653c1889) | embedded seed offsets cached per vtable wrote past a smaller object | `net::RestoreSeeds` only where the EmRandom vtable precedes | KEEP as E9, storage preallocated per slot instead of `unordered_map<DWORD, vector>` |
| R11 | Replay recorded duplicate frames; M3 150/30/3 desync (4cafbc6b, c4568204) | ReplayIO outside every memento | `ForEachReplayExtra` | DROP: offline Versus does not record; assert idle at arm |
| R12 | Every rollback cut the playing sounds (3475cb2c: 193 of 252 cut early) | the sound Actor's restore stops players started after the memento | `RestoreAll` skips the sound Actor | KEEP in `MementoStore` (skip list by vftable) |
| R13 | (new, [IDA]) Vfx objects killed or kept wrongly by every restore | the container compares spawn ids with `id.hi`; the sidecar's ids are `{frame, 0}` | none | REDO: `FrameKey {GGPO frame, spawn clock}` (section 2.2); X1 confirms |
| R14 | "Rollback refused (ring reset)"; fear of eviction by resim saves | `HasId` looked at the Time director only; ring semantics unknown | `System::HasId`, comment in `GgpoSave` | ABSORB: [IDA] newest-first find with cursor rewind; `MementoStore::Holds` checks every key |
| R15 | Rollback into an intro rewinds the flow so control never transfers | round restart resets the keys; intro timers in no memento | `g_introLock`, `RingValidCount`, refusal in `GgpoLoad` | ABSORB by R34 (no load ever targets a non-Fight frame) plus `Holds` + abort |

### 3.2 The simulation step

| # | Symptom | Root cause | His fix | Ours |
|---|---|---|---|---|
| R16 | Origin math 1 ULP apart live vs resim (2026-10-24) | D3D9 leaves x87 at 24 bit, sound code sets 53 bit only on live frames | `NetSimUpdate`: fldcw 0x027F, MXCSR 0x1F80 | KEEP in `SimFrame` |
| R17 | Sim RNG differs between peers | the EmRandom singleton (C 0x132B768) is also drawn by per-render code (HUD) | `g_simRng` swapped in per sim update, held at 0x5F3759DF outside a running round | REDO: swap kept; the stream starts from the room seed at arm and is simply saved and restored (no hold: there is no local intro any more) |
| R18 | Sim stream never matched (17d02bd4: 163/408 checks) | EmEffect's seed (C 0x11C9FF8) drawn by another thread | removed from the stream | ABSORB: EmEffect's seed is restored with the Eva pools by `EffectState` |
| R19 | Fighter seeds differ | Setting +0x70 from the time-seeded UI EmRandom | `MatchSeedHook` writes 0x5EED0000 while `g_ggpo` | REDO: `VersusLaunch` writes the room seed into the Setting (EMBER_VERSUS_RE Q1); no hook |
| R20 | Frame-0 diff between peers | Request bytes a select screen would write: chara +0x5A, +0x68; player +0x18, +0x300 | `StartedHook` zeroes them | ABSORB in `VersusLaunch` (writes every field); R3 gate: frame-0 peer hash equal |
| R21 | Setting fields from local options (CPU level, screen group, +0x104 table) | create-request reads the save | (Q1 of EMBER_VERSUS_RE, not built) | ABSORB in `VersusLaunch` |
| R22 | Fourth 2v2 battle desynced at frame 0 (1cacf8f7) | `ItemActor` memento copies bytes 12..316 of malloc'd memory | `ItemActorCtorHook` zeroes 0x1C0 | KEEP in `BattlePatches` |
| R23 | CPU or device-less players | Request player type/device | `StartedHook` all-human, device = index | ABSORB in `VersusLaunch` |
| R24 | Voice timing differs per language; voice mods | stub lengths come from ACBs; JP vs EN cue tables | fingerprint + `VoiceLanguage` in BuildId | KEEP (ember `BuildId`; not this package) |
| R25 | Frame 880 desync, projectile one frame older on the peer with more rollbacks (5e655fea) | off-screen death test clamps to the camera, which a resim leaves a few ULP off | `PatchProjectileCamera` (jz -> jmp, once per process, never undone) | REDO as a `CodePatch` applied for a netplay battle and reverted at its end, so offline battles keep the game's rule |
| R26 | Cole/Pac-Man projectile rows differ (c53ed9ff) | camera-facing projectile rows are a render product | `net::SkipCameraRows` in the hash | KEEP in `HashMasks` |
| R27 | Peers differ from frame 0 while playing identically | pose/bones (+0x12C..+0x1A2C), camera, Vfx containers, AI, Training, per-machine words (heap and image pointers) | `GameplayStates` blank lists | KEEP as a static `HashMasks` table, two scopes (local, peers) as SFV |
| R28 | False synctest asserts (fdb51d7e) | the synctest's live frame skipped the sim wrapper its replays used | live frame through `NetSimUpdate` | ABSORB: one `SimFrame::Run` for every pass |
| R29 | A local pad bit above 16 desyncs | packing dropped high bits for remotes only | `PadPack` unpack for every slot | ABSORB: `SfxtInput` carries u16 pads; every slot, local ones too, comes from the synchronised input |
| R30 | Sent input a frame stale | the game's own read is inside the update, after GGPO wants the input | `LivePad` calls readPads first | KEEP in `PadIo::ReadLocal` |
| R31 | Start paused one machine; frozen checksum | pause menu opens on one side | Start stripped from menu pad entries in netplay | KEEP in the menu-pad module (`MenuFlow`, not this package); asserted by R3 |
| R32 | Other-thread draws inside the swapped window; Eva from another thread | render thread on | render thread off (387a9f8a), then "Faster display" optional (0f3f52b4) | REDO: the render thread is off in every SFxT Ember build; no setting row. Revisit only with a two-copy proof with it on |

### 3.3 Flow, time, result

| # | Symptom | Root cause | His fix | Ours |
|---|---|---|---|---|
| R33 | FIGHT one frame apart; early 6-deep rollbacks, 20 held frames (509a566d SKEW) | each machine ran the intro locally and started GGPO at its own FIGHT | local intro on zero pads, then `StartGate` | DROP both: GGPO steps from battle frame 0 after `OnSessionSynced`, intro frames have ignored inputs. Fallback documented in X4 |
| R34 | Rollbacks into intros/KOs cannot replay | flow there waits on animation no memento holds | refusal in `GgpoLoad`, `FirstFightFrame`, zero pads outside a running round | ABSORB: `ggpo_set_inputs_ignored` (library port) on every frame that is not `InFight && RoundRunning` |
| R35 | Side ahead froze up to 9 frames (a2585fff) | timesync holds | holds spread 1 in 10 | DROP: continuous pacing, no holds |
| R36 | Rift settles lopsided; one side does every rollback | pacer clamps negative debt, gain 2/120 | one-sided `Pace` | REDO: SF4's two-way, generation-fenced shift (section 4.7) |
| R37 | "K.O." heard twice after a rollback across KO | the scene flow's announcer call repeats | `PlayingOutsideCall` | KEEP in `BattleSound` |
| R38 | Result decided late or differently per member | `kFinalLag = 12` age heuristic | `BattleTeardown` | REDO: result read on a GGPO-confirmed save frame (`IsConfirmedCheckpoint`), published once |
| R39 | SaveError screen tears the battle down (TEARDOWN3) | the game's save write during replayed frames | `SaveRequestHook` holds it until the result | KEEP in `BattlePatches`: held while a netplay battle is live, released when the session retires |
| R40 | No clean way out of a Versus battle mid-fight | offline has no "no contest" | online `EndBattleNoContest` | REDO: abort latch, then `LeaveBattle` writes PauseMenu +0x44 = 2 (EMBER_VERSUS_RE Q4/Q5), owned by `MenuFlow` |

### 3.4 Presentation

| # | Symptom | Root cause | His fix | Ours |
|---|---|---|---|---|
| R41 | Effects d+1 times too fast (native) / sparks cut, flicker, "ends right away" (with the patch) | Eva pools in no memento; tick policies cannot be right for both cases | `PatchEffectTick` skips the tick in resims | REDO: `EffectState` pool snapshot (ember/effects); patch deleted. R13 is a second cause of the same symptom |
| R42 | Background races under constant rollbacks | decor actors in no memento | `PatchDecorResim` (RTTI test per actor) | REDO: `PresentationActors` (ember/effects): decor live-only by vftable, DecorFx re-ticked |
| R43 | (effects RE) orphaned Ecbs, pool exhaustion, lost trail after a mispredicted hit | reclaim inside the rollback window | none | REDO: `VfxReclaim` (ember/effects) |
| R44 | Rollback replays start real sounds | sounds are side effects | `SoundStubs` "pure sounds", `SyncSounds` after each frame | KEEP verbatim (header) and re-homed (`BattleSound`) |
| R45 | Long voice lines cut by grunts (BETA6) | push-out by count stopped the real sound | released, not stopped | KEEP |
| R46 | "Evil" metallic voices (BETA13) | stub lost SetCallback/SetPosition | kept on the stub, applied by Sync | KEEP |
| R47 | A character silent for the rest of the round (BETA13) | stubs never ended | stub ends at cue length (ACB CueTable) | KEEP |
| R48 | Chained second voice line missing | chain ran on real audio timing | chain runs in the sim (`RunVoiceChain`) | KEEP |
| R49 | Sound found late by a rollback starts from its beginning (214b0a13) | | CRI start time +0x48 | KEEP |
| R50 | Sound of a taken-back frame heard (f8e9774a) | real sound starts on prediction | `SFXT_SOUND_HOLD` trial, off | DROP the switch; one later listening test decides (not a core requirement) |
| R51 | Life bars stuck after a rolled-back tag | cockpit cache in no memento | `HudChangeHook`, `HudResync`, cache ring | REPLACED 12-05 by `HudUndo`: the game's own history undone by the entries after the loaded frame's newest save (4.8) |
| R52 | Each swap undone a frame later | cockpit rewinds its own newest n events | cancel hooks pass n = 0 | KEEP: 0 outside a load; 12-05: a load passes the entries after its frame's newest save (4.8) |
| R53 | Freed cockpit read in the next offline battle (B162, SFXT-15) | cockpit adopted in an unstepped battle outlived it | `HudFollow` | ABSORB: `HudUndo` holds no game pointer; it is active per netplay battle only |

### 3.5 Session, GGPO, tools

| # | Symptom | Root cause | His fix | Ours |
|---|---|---|---|---|
| R54 | GGPO assert exits silently | `ASSERT` calls exit(1) | `ggpo_set_assert_handler` -> report | KEEP via the library's crash channel |
| R55 | Closing GGPO inside a callback crashes (SF4 v0.8.7) | the fork keeps calling advance after a close | (online closes in event paths) | ABSORB: `AbortLatch`, inert callbacks keep GGPO's frame count moving |
| R56 | Disconnect after 10 s | own constant | `SessionLayout` 10000 ms | REDO: library `GgpoDisconnectTolerance` (8000 / 1500) |
| R57 | Desync found late or never | sums final after an age, FNV-32, line exchange | `DesyncSums`, `FinalizeChecksums` | REDO: `ConfirmedCheckpoint` cadence 30, 64-bit `StateHash`, `BattleVerifier` |
| R58 | Room packet bound violated | 4-byte inputs vs `GgpoInputBytes = 8` | `PadPack` 2 x u16 | REDO: `SfxtInput` 8 bytes, `static_assert` |
| R59 | (online) native exchange, spectator round 2, override hooks | online director | `DirectorOverride`, `PatchSpectatorRound` | DROP |
| R60 | Online battle cancelled on any setup failure | his plan/layout/NetSession | `CancelOnlineBattle` | DROP: the library's room grant and `Battle::Enter` refusal |
| R61 | Lab crashes under Proton | hardware watchpoints armed unconditionally (`WatchAddresses`) | none | REDO: synctest needs no debug registers; watchpoints only behind a developer flag on Windows |
| R62 | Lab tested a different restore than netplay | `LabFrameStep` and `StressCheck` had their own sequences | partial | ABSORB: the synctest calls `GameBattle::Save/Load/Advance` only |
| R63 | Guest characters (MGM, PCM, BLC, CMG, WHC) | bone caches, props, integrity entries | `guests::*`, `IntegrityHook` | KEEP in the guests module (not this package); covered by R2/R3 runs. The caches' reset at every match's start (his `MatchSeedHook`, offline battles included) is `BattlePatches`' match-start listener, which the composition sets to `guests::ResetCaches` (2026-12-03) |
| R64 | Ember screen never drawn when Present stops passing the hook | another overlay takes Present | draw at the frame's end | KEEP in the shell; `FrameLimiter` hosts the frame-end detour and calls the shell first |
| R65 | The next desync is always a field nobody saved | no object coverage audit | reactive extras | OPEN: package B5 (record-twice/compare audit per class, plus the 18 globals) |
| R66 | Projectile spawn off by a frame invisible until later | `Projectile::Detail::Manager` blanked from the sum | blank | REDO: hashed in the local scope (synctest) now; in the peer scope once B5 lists its per-machine words |

**Count:** 66 requirements: KEEP 30, ABSORB 12, DROP 6, REDO 17, OPEN 1.
KEEP R1 R2 R3 R4 R5 R6 R7 R9 R10 R12 R16 R22 R24 R26 R27 R30 R31 R37 R39 R44 R45 R46 R47 R48
R49 R51 R52 R54 R63 R64 = 30; ABSORB R14 R15 R18 R20 R21 R23 R28 R29 R34 R53 R55 R62 = 12; DROP R11 R33 R35 R50 R59
R60 = 6; REDO R8 R13 R17 R19 R25 R32 R36 R38 R40 R41 R42 R43 R56 R57 R58 R61 R66 = 17; OPEN R65 = 1.

### 3.6 The five riskiest

1. **R13, the frame key's spawn clock.** If accessor slot 19 does not advance exactly once per battle update (hitstop,
   KO freeze, super freeze), an object spawned on a frozen frame after the target shares the target's clock and survives
   the restore with no arena state behind it. X1 measures it in the first lab run; the fallback is our own per-update
   counter written into the clock's field if it turns out to be ours to own (not verified that it is writable state).
2. **R65, uncovered state.** Every past desync was a field no memento holds. The audit (B5) is the only way to stop
   finding them in front of players.
3. **R41-R43, effects.** The pool restore is sound only if no other thread touches Eva during fight frames; the effects
   RE found a second thread drawing EmEffect's seed. R32 (render thread off) removes the likeliest culprit; the effects
   module's experiment 1 decides.
4. **R2-R4, R10, raw restores of regions that hold pointers.** Three crashes came from these (B14 R6025, the hit
   vector, the seed word). The typed live-word lists and the lab track check stay, and the synctest runs every guest.
5. **R33-R34, frame 0 through the intro under GGPO.** Correct by construction if the intro is deterministic from the
   loaded state; FRaccie's data says both machines reached FIGHT on the same frame count when simulated locally
   [log], which is the same assumption. X4 measures FIGHT's GGPO frame on both copies.

Pacing (R36) is sixth: [IDA] settles that shortening works; the gain is the only unknown.

---

## 4. Architecture (Q3)

### 4.1 Layers and the dependency rule

```text
src/game/      SFxT engine access: typed address tables, hooks in one transaction, views of engine objects,
               the battle's state pieces, the simulation step, the frame limiter.  Includes: Windows, Detours.
               Never the library, never netplay/.
src/netplay/   Game-agnostic rollback: the BattleGame seam, the 8-byte input, the GGPO session, checkpoints,
               pacing, the synctest core.  Includes: ggponet.h, library src/common/ only.  Never game/.
src/battle/    SFxT's rollback: GameBattle (netplay::BattleGame over game/), NetplayBattle (one battle).
               Includes: game/, netplay/.  Never library ui/, session/, sf4e/.
src/ember/     Library glue: RoomBattle, the library Battle adapter, SfxtVerification.  The only code that
               includes library ui/, session/, sf4e/ headers.
src/lab/       Developer builds only (SFXT_LAB=ON): SyncTestLab, StateDump, DevPair, LabBot, CoverageAudit.
               Includes: battle/, game/, netplay/.  Not linked into player builds.
```

`ember/` and `lab/` may include `battle/`; `battle/` may include `game/` and `netplay/`; nothing includes upward. CMake
enforces it: `sfxt_game`, `sfxt_netplay` (links `ggpo`, include path `sfxt-lib/src/common` only), `sfxt_battle`,
`sfxt_ember`, `sfxt_lab` are separate static libraries with only those `target_link_libraries` edges, so a wrong
include fails to compile.

### 4.2 Files and target sizes

All new files carry the project header; files derived from FRaccie's code carry his MIT notice (section 6).

| File | Lines (target) | Origin |
|---|---|---|
| `game/BattleAddresses.{hxx,cxx}` | 120 + 280 | values from `System.cxx kBuilds`, `MementoTable*.inc`, `OnlineBuild.cxx`, the RE docs; shape new |
| `game/MementoTable.inc`, `game/MementoTable.Community.inc` | 54 + 54 | **verbatim** |
| `game/HookSet.{hxx,cxx}` | 60 + 110 | new |
| `game/CodePatch.{hxx,cxx}` | 50 + 90 | `FindCode` from Sidecar + `PatchCode.hxx`; apply/revert new |
| `game/FrameLimiter.{hxx,cxx}` | 70 + 170 | `FrameEndHook` re-implemented |
| `game/BattleDriver.{hxx,cxx}` | 70 + 140 | the `System::Update` and System destructor detours |
| `game/battle/BattleObjects.{hxx,cxx}` | 140 + 160 | `System` walk (`Sfxt.hxx`), accessor, typed object refs |
| `game/battle/MementoStore.{hxx,cxx}` | 90 + 240 | re-implemented from `System.cxx` |
| `game/battle/BattleExtras.{hxx,cxx}` | 130 + 380 | re-implemented from `ForEachExtra`/`RecordExtra`/`RestoreExtra` |
| `game/battle/FighterTail.hxx`, `ActorTimers.hxx`, `MotionTracks.hxx`, `RngSeeds.hxx`, `ProjectileFacing.hxx` | 58 + 57 + 47 + 35 + 33 | **verbatim** from `src/sfxt/net/` |
| `game/battle/FlowState.{hxx,cxx}` | 80 + 190 | re-implemented from `FlowScene`/`InFight`/`RoundRunning`/`ReturnToFight` |
| `game/battle/SimFrame.{hxx,cxx}` | 70 + 160 | re-implemented from `NetSimUpdate` |
| `game/battle/PadIo.{hxx,cxx}` | 60 + 160 | from `ReadPadsHook`/`LivePad` |
| `game/battle/BattlePatches.{hxx,cxx}` | 60 + 200 | projectile camera, item zeroing, save hold |
| `game/battle/HashMasks.{hxx,cxx}` | 70 + 260 | the blank lists of `GameplayStates`, keyed by vftable |
| `game/battle/GameplayHash.{hxx,cxx}` | 50 + 170 | new (hashes the recorded entry, never records twice) |
| `game/battle/BattleSound.{hxx,cxx}` | 100 + 600 | `SidecarSound.cxx` re-homed, globals into one object |
| `game/battle/SoundStubs.hxx` | 495 | **verbatim** (`net/SoundStubs.hxx`) |
| `game/battle/HudUndo.{hxx,cxx}` | 55 + 65 | the cancel hooks re-homed; 12-05: the cache ring gone (4.8) |
| `game/battle/EffectState.*`, `VfxReclaim.*`, `PresentationActors.*` | (theirs) | `ember/effects` |
| `netplay/SfxtInput.hxx` | 65 | new |
| `netplay/IntroSkipPrompt.hxx` | 35 | new (12-06: the intro skip's ask and shared decision) |
| `netplay/ConfirmedPrompts.hxx` | 65 | new (12-07: a frame this machine's prompt is up on plays on confirmed inputs) |
| `netplay/BattleGame.hxx` | 120 | new (SFV `GameAdapter` shape) |
| `netplay/SavePool.hxx` | 120 | new |
| `netplay/RollbackSession.{hxx,cxx}`, `RollbackSessionCallbacks.cxx` | 220 + 420 + 300 | new, SF4 rules, SFV shape |
| `netplay/CheckpointLog.{hxx,cxx}` | 90 + 160 | new over `ConfirmedCheckpoint.hxx`, `sf4e__StateHash.hxx` |
| `netplay/FramePacer.{hxx,cxx}` | 80 + 150 | new over `sf4e__PacingController.hxx`, `FrameShiftMailbox.hxx` |
| `netplay/SyncTester.{hxx,cxx}` | 170 + 320 | ported from SFV `core/SyncTest.*` (Kate's code), plus a mispredict mode |
| `battle/GameBattle.{hxx,cxx}` | 100 + 340 | new |
| `battle/NetplayBattle.{hxx,cxx}` | 140 + 440 | new |
| `ember/RoomBattle.{hxx,cxx}` | 90 + 380 | new (SFV `ember/RoomBattle.cxx` shape) |
| `ember/SfxtBattleLink.cxx` | 260 | the library `Battle` adapter part of SfxtGame |
| `ember/SfxtVerification.cxx` | 160 | new (SFV `SfvVerification.cxx` shape) |
| `lab/SyncTestLab.{hxx,cxx}`, `StateDump.*`, `DevPair.*`, `LabBot.*`, `CoverageAudit.*` | each < 350 | new; `LabBot` from `BotPads` |
| `tests/netplay/MockBattle.{hxx,cxx}` | 90 + 260 | ported from SFV `testbed/MockFighter` |
| `tools/udp_impair.py`, `tools/rollback-run.sh`, `tools/checkpoints.py` | < 250 each | new |

Nothing above 600; `RollbackSession` split as SFV split its own when it passed 500.

### 4.3 Threading and ownership

**Everything is on the game thread** (the thread that runs `System::Update`), as SF4's `GGPO_LIFECYCLE.md` requires:
every GGPO call, every callback, every save/load, the pacer, the hash. The render thread is off in every build (R32), so
the frame end (`FrameLimiter`) and Present are on that thread too; `FrameLimiter` checks the thread id once per battle and
refuses to poll GGPO from another (one log line), so a configuration we did not expect degrades to "poll from the update
only" instead of racing. Debug builds assert the thread in `MementoStore`, `BattleExtras` and `RollbackSession`.

| Owner | Owns | Lifetime |
|---|---|---|
| `SfxtProcess` (the composition root in `ember/`, one object) | `HookSet`, `BattleDriver` registration, `FrameLimiter`, `RoomBattle`, `NetplayBattle`, `GameBattle` | process |
| `NetplayBattle` | `RollbackSession`, `FramePacer`, the `MatchPlan`, the phase | one armed match |
| `GameBattle` | `MementoStore`, `BattleExtras`, `FlowState`, `SimFrame`, `HashMasks`, the slot buffers, `EffectState` | bound per battle `System`, buffers kept across battles |
| `RollbackSession` | `GGPOSession*`, `SavePool`, `CheckpointLog`, gate, latch, `RollbackHud`, diagnostics | one GGPO session |
| `BattleSound`, `HudUndo`, `PadIo`, `BattlePatches` | their hooks' state | process; `BeginBattle`/`EndBattle` per netplay battle |

The 180 sidecar globals become members of these objects. Hooks reach their owner through one `static Owner* s_owner`
per hook file, set at `InstallInto` and asserted non-null: the only statics, because a detour has no context argument.

### 4.4 One battle, end to end

```text
ember/RoomBattle    Battle::Enter(room match) -> VersusLaunch.Arm(BattleLaunch) (menus package)
                    -> NetplayBattle::Arm(MatchPlan)              phase Armed; gate.OnNetplayBattleClaimed
game/BattleDriver   first System::Update of the Versus battle -> NetplayBattle::Update
NetplayBattle       GameBattle::Bind(system); BattlePatches::BeginNetplayBattle; BattleSound/HudUndo BeginBattle
                    callbacks.BattleLoaded() (NotifyRuntimeBattleLoaded); hold: return without updating
                                                                  phase WaitingForPeers
ember               OnSessionSynced -> NetplayBattle::OnSessionSynced
NetplayBattle       endpoints (GetRuntimeMatchEndpoints, ReleaseRuntimePortToGgpo, NoteRuntimeMatchStart)
                    RollbackSession::Start (ggpo_start_session, 2 players, input 8 B, delay, tolerance 8000/1500)
                    hold until GGPO RUNNING                       phase Running from the first stepped frame
every update        Step(local): ggpo_idle(0); add_local_input; synchronize; set_inputs_ignored;
                    GameBattle::Advance(Live); advance_frame (save inside); checkpoints; AfterFrame (sound, HUD)
                    result check on the confirmed frame           phase ResultFinal once published
after the result    keeps stepping (outro frames are ignored-input frames, deterministic on both)
                    MenuFlow sees ResultFinal and leaves the battle by its own route (EMBER_VERSUS_RE Q4)
System destructor   BattleDriver::BattleGone -> RollbackSession::Close, BattlePatches::End..., Disarm
abort (any time)    latch -> after the GGPO call returns: Close; phase Orphaned: the battle runs on neutral input
                    (SimFrame Live, zero pads), MenuFlow::RequestLeaveBattle(reason) every update until it is gone
```

A peer's disconnect after `ResultFinal` is not a failure (the library's `MatchResultKnown` rule). A connection warning
never freezes the simulation; only GGPO's prediction threshold holds a frame (the gate model).

### 4.5 The simulation step (`SimFrame`)

One function runs every simulated frame of every pass (live, resimulated, synctest check):

1. x87 control word 0x027F and MXCSR 0x1F80 in, the outside values saved (R16).
2. The EmRandom singleton's seed (S 0x1331994 / C 0x132B76C) swapped with the sim stream (R17); EmEffect's seed is not
   touched (R18).
3. `BattleSound::FrameScope` on (stubs), `BeginFrame` (stub ends, voice chain) (R44-R48).
4. `PadIo::Inject(pads)`: the readPads detour writes them into the director's +0x2C for this update.
5. One call of the original `System::Update` (the Detours trampoline).
6. Everything put back in reverse order; the stream kept.

`SimFrame::Resimulating()` is the one flag presentation hooks read (sound, `PresentationActors`). The stream starts at
`StartBattle(seed)` from the room's seed; nothing holds it at a constant.

### 4.6 Input

**GGPO input** (`netplay/SfxtInput.hxx`), one per playing machine:

```cpp
struct SfxtInput {
    std::uint16_t pad[2];   // [0] the machine's first fighter slot, [1] its second (2v2 on two machines; 0 in 1v1)
    std::uint32_t prompt;   // rematch answers, scene and requested Start edge; never reaches the pads
};
static_assert(sizeof(SfxtInput) == 8, "== sf4e::session::GgpoInputBytes");   // checked again in ember/RoomBattle.cxx
```

Introductions and stage-change cinematics play unless a fighter presses Start. Each machine reports IntroDemo or
FloorChangeDemo (bits 1 and 2); bit 0 is a Start edge remembered only for that scene. One request is enough when
everyone reports the same scene. The gate's answer applies only while the simulated scene matches. An instant rematch
asks anew. `game/battle/DemoSkips` supplies that answer only to the intro and floor checks. It suppresses local
skip answers at round results, match results and the outro: even with Start masked in the menu pad entries, the
game can ask its device list separately. The wall break, stage load and round progression stay with the game.
Spectators apply the same gates. Files use the resolved button already recorded for each frame, not live input.

The intro's frames are ignored (below), and there GGPO's guess of the other machine's input is not just unrolled but
stale: GGPO predicts by repeating the input it held when it began predicting, and only a counted misprediction or
catching up ends the guess, so a machine that runs ahead of the other's inputs (a link slower than the input delay) reads
the other's prompt word as it was when the guess began, for the whole intro (12-07: the two-session intro test on a 25 ms
link never skipped). `netplay/ConfirmedPrompts.hxx` makes every prompt decision rest on real words: the words decide on
gate frames only (every 30th; the frames between play their gate's decision), a decision needs every machine's bits, and
a gate this machine's own word carries a deciding bit on is played only once `ggpo_get_last_confirmed_frame` has reached
it (the step holds it as a prediction stall, its input already sent). GGPO's guess then ends when the other's input
catches up with the gate, and it hands that frame's real words. (Beta 18 to 21 waited on every frame a bit was up on,
which played the whole intro and WIN in lockstep on a slow link; the gates pay the wait twice a second.)
The WIN's rematch prompt (`netplay/RematchPrompt.hxx`, bits 29-30) uses the same wait: `Hold` needs all
machines on the prompt and `End` every choice. The display uses the last confirmed choices, never a prediction.

GGPO players are machines (GGPO matches endpoints by address). This slice is 1v1: two players, player p's `pad[0]` is
director slot p. The battle's pad word is 32-bit, but its values fit in 16 bits (the native wire truncates to 16; R29):
`PadIo` masks the local read to 16 bits before it is sent, and **every** slot, the local one included, is fed from the
synchronised input.

**Local read**: `PadIo::ReadLocal(slot)` calls the game's readPads on the director (the detour sees it is ours and does
not inject) and returns slot's word, as `LivePad` did (R30). The menu pads keep Start masked during a netplay battle
(R31, `MenuFlow`).

**Ignored inputs** (R34): before each `ggpo_advance_frame` (live and inside the advance callback) `RollbackSession` calls
`ggpo_set_inputs_ignored(session, game.InputsIgnored())`, and an ignored frame is advanced with zero pads
(`GivenInputs` rule from SFV: the input the game sees is a pure function of the frame's state and GGPO's input).
`GameBattle::InputsIgnored()` = `!(FlowState::InFight() && FlowState::RoundRunning())`, read from the state the frame
starts from. Consequences: no rollback starts on an intro, KO, win pose or between-round frame; a rollback started in
Fight may replay across the fight's end (E5-E7, E10 handle that); the round restart's key reset is never crossed.

**Delay**: the room grants each fighter's delay (library `InputDelay`, Auto bands start at SFV's); `ggpo_set_frame_delay`.

### 4.7 Pacing (`netplay/FramePacer`, `game/FrameLimiter`)

Exactly SF4's (`sf4e__Game__Battle__System__GgpoPacing.cxx`, `sf4e__Platform.cxx LimitPacedFrame`):

- **Who samples**: `NetplayBattle` once per outer battle frame, after `Step`, only when the gate lets frames advance;
  a prediction stall calls `OnPredictionStall` (which holds the next 45 samples) instead of sampling.
- **Sample**: `ggpo_get_network_stats(remote).timesync`: `OnRiftSample(local_frames_behind, remote_frames_behind)`;
  rift = (remote - local) / 2; EMA 1/15; dead zone 0.75 frames; gain 1/120 per side; outstanding debt clamped to
  2 x maxStep (3 ms). **Signed**: the side ahead lengthens frames, the side behind shortens them. No clamp of negative
  debt (the sidecar's `outstandingMs < 0 -> 0` is the one-sidedness, R36).
- **Mailbox**: `FrameShiftMailbox` (library): `Request(us)` with a generation, `Take()` at the limiter,
  `Complete(generation, appliedUs)`, `TakeApplied()` at the next sample, `Reset()` on session start and close, so a
  shift requested for an old session never lands in a new one.
- **Limiter** [IDA, S 0x56C380 / C 0x56BEF0; limiter = frame-end `this` - 0x5D8]: +0x5F0 last exit (QPC), +0x5F8 period
  (float s), +0x5FC lateness, +0x600 lateness threshold, +0x604 skip count, +0x608 skip state, +0x680/+0x684 skip limits,
  +0x728 Sleep(0) flag. It spins until `QPC - lastExit >= period` and then sets lastExit; a frame more than 1 % over the
  period adds to lateness, which past the threshold makes the next frames skip the spin. `FrameLimiter` writes the
  period for one frame: `ShiftedPeriodMs(period, elapsed, shift)` (shortening limited to the slack minus 0.25 ms, so the
  1 % lateness rule never fires), runs the original, restores the period unless something else changed it, and reports
  `AppliedShiftMs(period, measured, shift)` signed. It sleeps `LimiterSleepMs` before the spin (SF4 A-007).
- **Fallback** (only if R5 fails both ways): one-sided at 12/120 as SFV measured. Not expected: [IDA] shows the engine
  honours shortening exactly as USF4's does.

### 4.8 Effects, sound and HUD in the save order

Save: mementos, extras, flow, stream, sound stubs, **then** `EffectState::Save(frame)`. Load: flow first, then
mementos (whose `Vfx::Impl::Container::vf7` kills the Vfx objects born after the frame and releases their Ecbs),
extras, flow words, stream, sound, **then** `EffectState::Restore(frame)` and `VfxReclaim::AfterRestore()`; the
pools must be written after the containers have released what they release (effects doc 4.2). The effects module keys by
GGPO frame in its own 16-deep ring; our 10 save slots are always inside it. Its `RestoreResult` other than `Restored` is
logged and counted, never fatal: effects are presentation.

Sound: `BattleSound` saves the stub set per slot, restores it on load and calls `SoundsRestored(frame)` (the announcer
dedupe, R37); `Sync` runs once after each outer frame (`GameBattle::AfterFrame`), never per resimulated frame (SF4 rule).
HUD (as built 2026-12-05, replacing the cache ring of R51): the game's HUD keeps its own per-record history of every
event that moves the bars (Change, PandoraStart/End, CombinationStart/End, the gauge and gem events; Steam S 0x84C360),
committed by the cockpit's slot 6 (S 0x849D30 -> 0xBB88F0 / 0xBB6B50, 30 deep) and undone n entries at a time by its
slot 7 (S 0x84C710 -> 0xBB9940 / 0xBB8110). The engine's n comes from the input clock, which stands still on frozen
frames while Ember records every GGPO frame; so inside a netplay battle the two undo hooks take Ember's own count, the
entries recorded after the restored state's save along the current timeline (`HudUndo` keeps the saves' frames,
`HudUndo::Rewind` around `RestoreMementos` drops the later ones), and 0 at any other time (R52). The count follows the
frame, not the slot: the sync test loads a frame from a slot saved on a timeline an earlier load dropped (same state,
not the same entries after it), and counting by the slot's record undid the entry recorded with that save, a Cross
Assault start no replay plays again (lab seed 12, 2026-12-05). The cache ring followed Change only: a Cross Assault replayed by a rollback put the partner's
bar in front of the other fighter's damage (Discord 12-05). Nothing runs after the outer frame for the HUD any more.

### 4.9 Hashes and verification

- **Two scopes** (SFV): `Local` covers everything a restore writes except proven render-only bytes (fighter pose and
  bones, the camera); the synctest uses it. `Peers` is FRaccie's proven `GameplayStates` scope (R27: AI, Training,
  `Projectile::Detail::Manager`, `View::Director` and `Vfx::Impl::Container` blank; fighter pose; the per-machine word
  lists; camera-facing projectile rows) plus the sim stream. Both scopes are a static `HashMasks` table keyed by vftable
  (no RTTI string search per object, no per-call learning).
- **Never record twice to hash.** `GameplayHash` reads the entry `MementoStore::Record` just wrote, through the key's
  metadata, without `FindById` (which would move the cursor). Words inside a memento that point at buffers the memento
  allocates (the reason FRaccie recorded twice) are listed per class in `HashMasks` by the discovery mode of
  `lab/CoverageAudit` (record twice, list differing words), committed as data.
- **Cadence and confirmation**: `CheckpointLog` hashes save frames where `IsCheckpointCadenceFrame(frame)` (every 30) in
  the `Peers` scope, keeps the newest per frame (a resim replaces it), and publishes a frame once
  `IsConfirmedCheckpoint(frame, ggpo_get_last_confirmed_frame)`. `ember/SfxtVerification` implements
  `session::BattleVerifier` over it: `Step` sends the published hashes (`BattleHashV2`) and reconciles remote ones in
  frame order (`ReconcileRemoteHashes`). A mismatch is diagnostics-first (log, `StateDump` of the kept image, report),
  never a match end (library `DESYNC_V2.md`).
- **The result** uses the same confirmation: the first save frame whose time state counts the match played
  (`ReadTeamResults`) and is confirmed decides `BattleResult`; published once (R38).

### 4.10 SyncTest and the lab

`netplay/SyncTester` (SFV's algorithm, game-agnostic) plays one frame per step, saves every frame, and from a schedule
seed restores 1 to N frames back at random intervals (overlapping, every depth on every kind of frame), replays with the
same inputs and compares `Local` hashes per frame. Two additions: **mispredict mode** (replay first with perturbed inputs,
restore, replay with the true ones, compare with the first pass: this exercises born-after kills, Vfx reclaim, sound
take-backs) and **ignored-frame rule** (no check restores to an ignored frame, as GGPO never would).

`lab/SyncTestLab` runs it in game as the battle driver (`SFXT_SYNCTEST=<N>[,seed][,mispredict]`) on a lab Versus
battle with `LabBot` on both slots. On the first mismatch it logs the frame, the inputs, and per memento class and extra
region the first differing byte ranges (library `RollbackAudit::Diff` on the kept images), and writes `StateDump` files
for `tools/checkpoints.py`. **No debug registers**: the sidecar's hardware watchpoints (`WatchAddresses`) crash under
Proton (R61); `CoverageAudit` replaces their purpose with record-twice and before/after-update diffs, and a Windows-only
`SFXT_LAB_WATCH` keeps watchpoints for a desktop session.

GGPO's own synctest (`ggpo_start_synctest`, check distance N) is also reachable through `RollbackSession::Config` as a
smoke of the real callback path; `SyncTester` is the primary tool because it varies depth and mispredicts.

### 4.11 Hooks and addresses

`game/BattleAddresses` is one typed table per exe build (`ExeBuild::Steam`, `ExeBuild::Community`; detection stays with
the port base's `DetectBuild`), grouped by concern:

```cpp
struct Code { std::uintptr_t va; };     // a function
struct Vtable { std::uintptr_t va; };   // a primary vftable
struct Global { std::uintptr_t va; };   // a data address
struct BattleAddresses {
    struct { Code update, destructor; Vtable vtable; } system;
    struct { Code readPads; Vtable director; } input;
    struct { Vtable timeDirector, matchDirector, replayDirector, charaActor, projectileActor, soundActor, decorActor;
             const MementoEntry* mementos; std::size_t mementoCount; } objects;
    struct { Code findById, initialize; } mementoKey;                 // checks and audit only, never called by netplay
    struct { Code sceneExit, sceneEnter; } flow;
    struct { Code actionComponent, voiceComponent; } components;
    struct { Global emRandomSingleton; Vtable emRandom; } rng;
    struct { Code frameEnd; } limiter;
    struct { Code play, stop, playing, cue, setCallback, setPosition, stopCategories, actorDtor; Global cueSheets; } sound;
    struct { Code cancelSwaps, cancelEvents; } hud;  // the HUD's two undos (4.8)
    struct { Code itemActorCtor, saveRequest; } patches;
    struct { Global io; Vtable io_vtable; } replay;                  // the idle assertion only
};
const BattleAddresses* BattleAddressesFor(ExeBuild);                  // null: netplay refused on this exe
```

Byte-pattern patches (`CodePatch`) are found once at install and applied or reverted under one `VirtualProtect` each.
`HookSet` collects every `DetourAttach` of the rollback core and commits them in **one** transaction at process start
(after the port base's own transaction); a failed commit detaches all of them, logs which one failed, and the process
refuses netplay (the offline game still runs). No literal address appears outside `BattleAddresses.cxx` and the two
memento tables.

### 4.12 Library pieces used as they are, and later slices

- GGPO port v21 (19 patches) with its defaults: input repair on (`stalled-input-repair`, `SF4E_GGPO_INPUT_REPAIR`),
  `send-errors` failing a bind fast, `bound-input-decoding`, `reject-invalid-udp-messages`, `confirmed-frame-accessor`
  (`ggpo_get_last_confirmed_frame`), `ignored-inputs` (`ggpo_set_inputs_ignored`), `assert-handler`.
- `GgpoGateModel`, `AbortLatch`, `GgpoDisconnectTolerance`, `ConfirmedCheckpoint`/`GgpoTimeline`, `sf4e__StateHash`,
  `PacingController`, `FrameShiftMailbox`, `RollbackHud`, `sf4e__RollbackDiagnostics`, `RollbackAudit`, `InputDelay`.
- **Spectators** (next slice, after R4): `RollbackSession::Config` gains watchers; P1 adds GGPO spectators
  (`spectator-handle-control`), `SpectatorPolicy` drops slow ones from the outer tick, a watcher runs
  `ggpo_start_spectating` with `SpectatorCatchUp`; a watcher never rolls back, so `GameBattle` is driven with
  `FramePass::Live` and checkpoints are taken after each played frame under the frame number the players save it as.
  The shape is SFV's `RollbackSessionWatchers.cxx`.
- **2v2** (later): three or four machines are more GGPO players with the same `SfxtInput` (`pad[1]` for a second local
  fighter); the library's 4-seat tables are the precondition (PORT_DESIGN M5).

---

## 5. Interfaces, file by file

Namespaces: `sfxt::game`, `sfxt::netplay`, `sfxt::battle`, `sfxt::ember`, `sfxt::lab`. Signatures are the contract
between packages; bodies are the packages' own. Every function below runs on the game thread unless it says otherwise.

### 5.1 `netplay/` (game-agnostic)

```cpp
// netplay/SfxtInput.hxx  (section 4.6)
struct SfxtInput { std::uint16_t pad[2]; std::uint32_t prompt; };
constexpr int kMaxMachines = 2;                        // this slice: 1v1
struct FrameInputs { std::array<SfxtInput, kMaxMachines> machine{}; bool operator==(const FrameInputs&) const = default; };

// netplay/BattleGame.hxx: the seam, as SFV's GameAdapter
enum class FramePass { Live, Resim, Check };
enum class HashScope { Local, Peers };
class BattleGame {
public:
    virtual ~BattleGame() = default;
    virtual std::string_view BuildId() const = 0;
    // Once per session, before the first save: preallocate `slots` save slots. False: refuse (reason in *why).
    virtual bool PrepareSlots(int slots, std::string* why) = 0;
    // State before input `frame` into `slot`. False: the state cannot be saved faithfully; latch StateFailure.
    virtual bool Save(int slot, int frame) = 0;
    // Back to what Save(slot) recorded. False: a restore was refused before anything was written, or failed after
    // writing; either way the session must not go on (it aborts).
    virtual bool Load(int slot) = 0;
    // Exactly one deterministic frame with these inputs (zero pads on an ignored frame: the session already zeroed them).
    virtual void Advance(const FrameInputs& inputs, FramePass pass) = 0;
    // Whether the next frame reads the players' inputs, from the state it starts from.
    virtual bool InputsIgnored() const = 0;
    // Hash of what Save(slot) recorded, in `scope`. Called right after that Save, before any other Save or Load.
    virtual std::uint64_t HashSlot(int slot, HashScope scope) const = 0;
    // After each outer frame (not per resimulated frame): presentation catches up (sound Sync, HUD).
    virtual void AfterFrame() = 0;
    // Latched reason the game can no longer keep its state faithful, or null.
    virtual const char* StateFailure() const = 0;
    // Diagnostics (synctest, desync dumps). Defaults do nothing.
    virtual void KeepImage(int slot, int tag) { (void)slot; (void)tag; }
    virtual std::string DescribeDifference(int tagA, int tagB) const { (void)tagA; (void)tagB; return {}; }
};

// netplay/SavePool.hxx: what GGPO's buffer points at
struct SaveSlot { bool used = false; int frame = -1; int index = -1; };
class SavePool {
public:
    static constexpr int kSlots = 8 + 2;               // GGPO MAX_PREDICTION_FRAMES + 2
    SaveSlot* Acquire(int frame);                      // null: none free (session aborts: "rollback_buffer_full")
    bool Owns(const void* buffer) const;               // validates GGPO's pointer (SF4's free_buffer checks)
    void Release(void* buffer);                        // GGPO free_buffer
    void ReleaseAll();
    static unsigned char* Inert();                     // the token for saves of an inert (fatal) session
};

// netplay/RollbackSession.hxx
class RollbackSession {
public:
    struct Config {
        Seat seat;   // SessionSeat.hxx: FighterSeat {side, inputDelay, link, watchers}, WatcherSeat {link},
                     // SyncTestSeat {distance}; the seat makes the session's role at Start
        LogSink log;
    };
    enum class StepResult { NoSession, Waiting, Advanced, PredictionStall, Failed };
    struct Rift { double localFramesBehind, remoteFramesBehind; int pingMs; };
    struct Link { bool warning, stalled; int disconnectCountdownMs, appliedDelay, pingMs; };
    struct Checkpoint { int frame; std::uint64_t hash; };
    struct Stats { std::uint64_t advanced, rollbacks, resimulated, stalls, checkpoints; int deepest; };

    explicit RollbackSession(BattleGame& game);
    ~RollbackSession();                                     // Close()
    bool Start(const Config& config, std::string* error);   // ggpo_start_session, tolerance, delay, assert handler
    StepResult Step(const SfxtInput& local);                // one outer battle frame (section 4.4)
    void Poll();                                            // ggpo_idle(0) from the frame end; never sleeps
    void Abort(std::string_view reason);                    // latched inside a callback, completed after it
    void Close();                                           // never from a callback
    bool Running() const;  bool Failed() const;  std::string_view FailureReason() const;
    int Frame() const;  int LastConfirmedFrame() const;
    const FrameInputs& LastInputs() const;                  // the inputs of the frame Step just advanced
    bool ReadRift(Rift* out) const;
    Link LinkState() const;
    unsigned RecentRollbackFrames() const;  sf4e::RollbackHud::Totals RollbackTotals() const;
    bool TakeConfirmedCheckpoint(Checkpoint* out);          // frame order; CheckpointLog
    const Stats& GetStats() const;
};
```

**As built (A1).** Where the code departs from the signatures above, and why:

- `SfxtInput.hxx`: `kGgpoInputBytes = 8` names the room's input size beside the `static_assert` (this layer may not
  include `session/`; `ember/RoomBattle.cxx` asserts the two equal). `BattleInputs(synced, ignored, introSkip)` is the
  one rule for what a frame gives the game (prompt bits cleared always, pads too on an ignored frame), used by every
  pass; the decision itself is `netplay/IntroSkipPrompt.hxx`'s.
- `SavePool`: `Owns` became `Classify(buffer)` (`Held`, `Inert`, `Free`, `Foreign`) plus `Held(buffer)`, and `Release`
  returns the kind, so a bad free is reported by what it was instead of a bool. The inert token is the pool's own
  member, not a static. The bodies live in `SavePool.cxx` (the target's first compiled file).
- `RollbackSession`: why a session ended is typed, `Failure GetFailure()` (`PeerLeft`, `CannotSend`, `GgpoRefused`,
  `StateLost`, `Aborted`) beside `FailureReason()`, so `NetplayBattle` picks the notice without parsing text.
  `StepResult` gains `Skipped` (GGPO's `IN_ROLLBACK` / `INPUT_DROPPED`, the gate's `POLICY_SKIP_OTHER`). `ReadRift()` and
  `TakeConfirmedCheckpoint()` return `std::optional`. `Config` gains `log`, a `LogSink` (`NetplayLog.hxx`): this layer
  has no logger of its own. `Frame()` is the GGPO frame whose state the game holds (`GgpoTimeline::Held`), kept after
  `Close` with the failure and the totals; everything a session keeps is one `Run` value that `Start` replaces whole.
- **No assertion handler.** `Start` does not call `ggpo_set_assert_handler`: it is process-wide, and the host's crash
  path owns it (SF4's `CrashDiagnostics`, SFV's `CrashRecord`); `ember/` sets it with the rest of the crash channel. The
  tests set their own, which fails the test.
- `Checkpoint` is `CheckpointLog.hxx`'s type (`RollbackSession::Checkpoint` would make the two headers include each
  other); `Take()` returns `std::optional`. `Confirm` runs only between GGPO calls (after each `Step` and `Poll`):
  inside one, a rollback may be about to save a confirmed frame again. Storage is fixed: 2 pending checkpoints (the
  prediction window plus the largest delay is under one cadence) and a 64-entry outbox whose overflow drops the oldest,
  counted in the close line.
- The synctest seat's role hands GGPO the save's `Local` hash as its checksum and keeps no checkpoints (the synctest backend
  has no confirmed frame); it has no ignored inputs either, which `BattleInputs` makes harmless.
- `FramePacer::Sample` has a second form, `Sample(const PaceSample&)` (`Gated`, `Stalled`, `Measured` with the rift):
  `Sample(session)` only reads the session into one, and the R1 (e) test drives the pacer on simulated time with it.
  `Reset` touches only the pacing side; a limiter call in flight is fenced by the mailbox's generation.
- CMake: `sfxt_netplay` also links the library's `ember_neutral`, as `$<LINK_ONLY:...>`, for the definitions behind
  two `common/` headers (`sf4e__GgpoGate.cxx`'s result policy, `sf4e__RollbackDiagnostics.cxx`); no include folder of it
  reaches the target.

`RollbackSession` rules (SF4 `NETPLAY_INVARIANTS.md`, SFV `RollbackSession.hxx`): one `GgpoGateModel` (startup gate until
`RUNNING`, prediction stall per frame, fatal latches, connection warnings never block); one `AbortLatch`, every callback
body inside its scope, `DrainPendingAbort` after each GGPO call; callbacks become inert once fatal (save returns the
inert token, advance only calls `ggpo_advance_frame`) so GGPO's frame count never falls short; `ggpo_idle(0)` before
`add_local_input` and from `Poll`, never a non-zero timeout; the timesync event is logged only; disconnect tolerance from
`GgpoDisconnectTolerance::Apply`; `ggpo_set_assert_handler` to the library's report path; the published session is found
by callbacks through one scoped static (`ActiveScope`, as SFV), so the loopback tests can run two sessions in one
process. Telemetry: `RollbackHud` per restore and replayed frame; `sf4e::diag` timers around save, load, advance and the
callbacks when `SF4E_ROLLBACK_DIAGNOSTICS=1`; a 15 s window line (ping, delay, rollbacks, deepest, replayed, held,
slowest frame, rift) as both earlier implementations log.

```cpp
// netplay/CheckpointLog.hxx
class CheckpointLog {
public:
    void Reset();
    bool Wants(int stateFrame) const;                      // IsCheckpointCadenceFrame
    void Saved(int stateFrame, std::uint64_t hash);        // the newest replaces an older one of the same frame
    void Confirm(int lastConfirmedInput);                  // moves confirmed frames to the outbox, frame order
    bool Take(RollbackSession::Checkpoint* out);
};

// netplay/FramePacer.hxx
class FramePacer {
public:
    void Reset();                                          // session start/close: pacer + mailbox
    void Sample(const RollbackSession& session);           // once per outer frame (section 4.7)
    double LimiterPeriodMs(double periodMs, double elapsedMs);  // limiter thread side: Take() and ShiftedPeriodMs
    void LimiterDone(double periodMs, double frameMs);     // AppliedShiftMs -> Complete(generation)
    const sf4e::pacing::PacingController& Controller() const;
};

// netplay/SyncTester.hxx (SFV's, extended)
class SyncTester {
public:
    struct Config { int distance = 8; std::uint32_t scheduleSeed = 0; bool mispredict = false; std::uint32_t perturbSeed = 1; };
    struct Report { int frame = -1; int depth = 0; std::string detail; };
    SyncTester(BattleGame& game, const Config& config);
    bool Step(const FrameInputs& inputs);                  // one rendered frame; false at the first mismatch
    const Report& FirstMismatch() const;
    std::uint64_t Checks() const;
};
```

### 5.2 `game/`

```cpp
// game/BattleDriver.hxx: who runs a battle update
enum class SimPass { Live, Resim, Check };
class BattleUpdate {                                       // one call of the detour
public:
    void* System() const;
    int RunOriginal();                                     // the trampoline: the game's own update, once
};
class BattleDriver {
public:
    virtual ~BattleDriver() = default;
    virtual int Update(BattleUpdate& update) = 0;          // instead of the original, while registered
    virtual void BattleGone(void* system) = 0;             // System slot 0 (deleting destructor) ran
};
void SetBattleDriver(BattleDriver* driver);                // null: the game's own update
void InstallBattleDriver(HookSet& hooks, const BattleAddresses& a);

// game/FrameLimiter.hxx
class FrameEndClient {
public:
    virtual ~FrameEndClient() = default;
    virtual void BeforeLimiter() {}                        // e.g. the shell's overlay fallback, NetplayBattle's Poll
    virtual double LimiterPeriodMs(double periodMs, double elapsedMs) { (void)elapsedMs; return periodMs; }
    virtual void LimiterDone(double periodMs, double frameMs) { (void)periodMs; (void)frameMs; }
};
void InstallFrameLimiter(HookSet& hooks, const BattleAddresses& a);
void AddFrameEndClient(FrameEndClient* client);            // at most one client may change the period (asserted)

// game/HookSet.hxx
class HookSet {
public:
    void Attach(void** target, void* detour, const char* name);
    bool Commit();                                         // one Detours transaction; on failure nothing stays attached
    void DetachAll();
};

// game/CodePatch.hxx
class CodePatch {
public:
    CodePatch(const char* name, std::span<const short> pattern, std::size_t offset, std::span<const std::uint8_t> bytes);
    bool Find();                                           // exactly one match, else false (logged)
    void Apply();  void Revert();  bool Applied() const;
};

// game/battle/BattleObjects.hxx
struct MementoId { std::uint32_t lo, hi; };
using FrameKey = MementoId;
class BattleSystem {                                       // a view of Battle::Detail::System; owns nothing
public:
    BattleSystem(void* system, const BattleAddresses& a);
    template <class F> void ForEachObject(F&& f) const;    // actors (+0x14) then directors (+0x1C), map order
    template <class F> void ForEachDirector(F&& f) const;
    void* Find(Vtable v) const;                            // first object with this primary vftable
    std::uint32_t SpawnClock() const;                      // accessor slot 19 (through the Time director's +0x4C)
    std::uint8_t* TimeState() const;                       // accessor slot 13, cached per battle (one reference kept)
    std::uint8_t* FlowMachine() const;                     // +0x24
    std::uint8_t* PauseObject() const;                     // +0x54
};

// game/battle/MementoStore.hxx  (As built: free functions, see the note after this block)
class MementoStore {
public:
    explicit MementoStore(const BattleAddresses& a);
    FrameKey Record(const BattleSystem& s, std::uint32_t ggpoFrame);   // slot 6 on every object
    bool RingsDeepEnough(const BattleSystem& s, std::string* why) const; // every key capacity >= 16 (after a save)
    bool Holds(const BattleSystem& s, FrameKey key) const;  // every DIRECTOR's key has it (read-only scan)
    void Restore(const BattleSystem& s, FrameKey key);      // slot 7 on every object except the sound Actor
    // Read-only view of what Record(key) wrote, for hashing and dumps: never FindById (it moves the cursor).
    template <class F> void ForEachRecorded(const BattleSystem& s, FrameKey key, F&& f) const; // f(object, bytes, size)
};

// game/battle/BattleExtras.hxx
enum class RegionKind : std::uint8_t { Plain, FighterTail, Motion, EmbeddedSeed };
class BattleExtras {
public:
    explicit BattleExtras(const BattleAddresses& a);
    // Per battle: find the owners (input director, fighters' tail/motion/voice, Time state, pause object, Match
    // director), size `slots` preallocated buffers, check ReplayIO idle. False refuses netplay for the battle.
    bool Bind(const BattleSystem& s, int slots, std::string* why);
    void Unbind();
    void Save(int slot, const BattleSystem& s);           // E1-E9, projectiles' timers included (address-keyed)
    void Restore(int slot, const BattleSystem& s);        // per kind; an owner gone since the save is skipped (counted)
    template <class F> void ForEachSaved(int slot, F&& f) const;   // f(region, bytes): hashing (Local) and dumps
    std::uint8_t* InputDirector() const;                  // E1's owner, for PadIo
};

// game/battle/FlowState.hxx
class FlowState {
public:
    void Bind(const BattleSystem& s, const BattleAddresses& a);
    bool InFight() const;                                 // machine state is Battle::Flow::Main::Fight (by vftable)
    bool RoundRunning() const;                            // Match director +0x9C bit 16
    void Save(int slot);
    bool BeforeRestore(int slot);                         // false: slot not a Fight frame (never expected; aborts)
    void Restore(int slot);
};

// game/battle/SimFrame.hxx
struct SlotPads { std::array<std::uint16_t, 4> pad{}; };
class SimFrame {
public:
    SimFrame(const BattleAddresses& a, PadIo& pads, BattleSound& sound);
    void StartBattle(std::uint32_t seed);
    int Run(BattleUpdate& update, const SlotPads& pads, SimPass pass);   // section 4.5
    std::uint32_t Stream() const;  void SetStream(std::uint32_t stream);
    static bool Resimulating();                           // true while a Resim or Check pass runs
};

// game/battle/PadIo.hxx
class PadIo {
public:
    void InstallInto(HookSet& hooks, const BattleAddresses& a);
    std::uint16_t ReadLocal(int slot);                     // game's readPads now; low 16 bits of slot's word
    void Inject(const SlotPads& pads);  void StopInjecting();
};

// game/battle/BattlePatches.hxx
class BattlePatches {
public:
    void InstallInto(HookSet& hooks, const BattleAddresses& a);   // ItemActor ctor zeroing (always), save request hook
    void BeginNetplayBattle();                            // projectile camera patch on, game saves held
    void EndNetplayBattle();                              // patch reverted, the held save started
};

// game/battle/HashMasks.hxx, GameplayHash.hxx
struct ByteRange { std::uint32_t begin, end; };
struct ClassMask { Vtable vtable; bool skipLocal, skipPeers; std::span<const ByteRange> local, peers; bool cameraRows; };
std::span<const ClassMask> HashMasksFor(ExeBuild build);
std::uint64_t HashRecorded(const MementoStore& store, const BattleSystem& s, FrameKey key, const BattleExtras& extras,
                           int slot, std::uint32_t simStream, bool peers);   // 64-bit FNV-1a (sf4e::statehash style)

// game/battle/BattleSound.hxx (SidecarSound re-homed; SoundStubs.hxx verbatim)
class BattleSound {
public:
    void InstallInto(HookSet& hooks, const BattleAddresses& a);
    void BeginBattle();  void EndBattle();                // ResetSounds / EndNetplaySounds
    class FrameScope;                                     // RAII: stubs on for one simulated frame
    void BeginFrame();                                    // stubs at their end end (voice chain runs)
    bool PrepareSlots(int slots);                         // snapshot capacity reserved once
    void Save(int slot);  void Restore(int slot, int frame);
    void Sync();                                          // after each outer frame
};

// game/battle/HudUndo.hxx (as built 2026-12-05, 4.8; replaced HudResync and its Save/Restore/AfterFrame)
class HudUndo {
public:
    void InstallInto(HookSet& hooks, const BattleAddresses& a);   // the two undo hooks
    void BeginBattle();  void EndBattle();
    void Saved(int frame);                                        // after each memento record
    class Rewind { public: Rewind(HudUndo& hud, int frame); ~Rewind(); };     // around a load's RestoreMementos
    int UndoCount(int engineCount) const;
};
```

**As built (B2), `game/battle/`.** Departures from the block above, each for a reason:

- `BattleSystem(void* system, const BattleAddresses&, const void* image)`: the image the vftable VAs resolve against (the
  tests' fake image). `SpawnClock()` reads Input::Detail::Director +0x58 (what slot 19 reads) instead of calling slot 19.
  `TimeState()` moved to `EngineCalls` (it calls game code); `PauseObject()` is `Control()` (System +0x54 is the update
  control struct; the pause mask and release are its +0x14/+0x18). Added: `Contains(object, vtable)` (an owner still
  alive), `MementoClassOf(object)`, `InputDetail()`.
- `MementoStore` is a set of free functions (the rings are the engine's; the store has no state of its own):
  `FrameKeyAfterUpdate`, `RecordMementos(s, ggpoFrame) -> FrameKey`, `RestoreMementos(s, key) -> MementoRestore`
  (counts, whether the sound Actor was met), `CheckMementoRings(s) -> RingCheck` (`RingsDeepEnough` with a typed
  reason), `MementosHold(s, key)`, `FindDirectorKeys(s)`. The directors' key offsets are a table in MementoStore.cxx
  (Time +0x58, Match +0x1CC, Rank +0x118, Replay +0x68, Training +0x1DC, View +0x11C, BlackOut +0x80,
  Input::Detail::Director +0x2012C; read from each class's slot 4, identical in both exes); four director vftables were
  added to `BattleAddresses.inc` for it, and `flow.fightScene` (S 0xE3E4AC / C 0xE3947C). **`ForEachRecorded` is not
  built**: reading a recorded entry needs every class's key offset, not only the directors'; B3 adds the per-class
  offsets (from each class's slot 4, or CoverageAudit's discovery) and reads the entry through `GameMementoKey::Newest`,
  which never moves the cursor.
- `EngineCalls` (new, `game/battle/EngineCalls.*`): the one boundary that runs game code (the ActionComponent, voice and
  time-state getters, the ReplayIO singleton, the scene machine's exit and enter); `GameEngineCalls` is the game's,
  the tests put a fake behind it.
- `BattleExtras(EngineCalls&)`, `Bind(s, slots) -> ExtrasBind` (typed reasons), `Save(slot, s) -> ExtrasSave`
  (`TooManyRegions` fails the whole save), `Restore(slot, s) -> ExtrasRestore` (counts: owners gone, live windows kept,
  seeds moved), `Saved(slot)` and `SavedBytes(slot, region)` instead of the `ForEachSaved` template. Projectile timers and
  seeds are found again at each save inside 512 preallocated regions per slot; an owner is checked alive by address and
  vftable before its region is written back.
- `FlowState(EngineCalls&)`, `Bind(s, slots) -> FlowBind`, `BeforeRestore -> FlowRestore` (NotSaved, NotAFightFrame,
  NoFightScene, SwitchFailed), `Restore -> bool` (false: a request string on the heap, never copied).

**As built (B3), hashing.** Departures from the block above, each for a reason:

- **The rings share one template** [IDA, both exes]: `GameMementoKey::Initialize` has exactly 19 callers per exe, 18 of
  them the slot 6 of the classes that record into a ring of their own (`cmp [ebx+key], 0; lea edi, [ebx+key]` at +0x32,
  `Initialize(key, this + 0x54, online ? 20 : 50)`, the item subclasses jumping to ItemActor's), the 19th the input
  director's (key +0x2012C on its Detail::Director, 50 deep, nothing in mode 2). Only the key offset differs, the same in
  both exes: 21 `RING(group, field, key)` rows in `BattleAddresses.inc`, which `tools/check_addresses.py` verifies in each
  exe (the template, the key, and that every call of Initialize lies in a listed record). The buffer is
  `capacity * (Size() + 12)` bytes (`GameMementoKey::bytes`), so an entry's size needs no game call. The components and
  the other memento classes have no key: their owner's memento holds them.
- `ForEachRecorded(s, key, f)` is a free function in `MementoStore.hxx`, `f(const RecordedEntry&)` with a status (Entry,
  Stale, Unknown); it reads the entry just before the cursor (`GameMementoKey::JustRecorded`), never `FindById`. `RingOf`
  serves it, `FindDirectorKeys` and the audit; B2's own director offset list is gone.
- `HashMasks`: `ClassMasks(const BattleAddresses&)` (22 rows: every ring class, checked against both exes' rings by
  `hash_masks_test`), `RegionMasks()` (the fighter tail's live words, the motion block's Action pointer and its 80 track
  pointers), groups with a scope (Both, PeersOnly) and a reason. Offsets are memento offsets: FRaccie's lists were
  `memento - 4`.
- `GameplayHash(a).Hash(s, SavedState{key, extras.Image(slot), simStream}, HashScope)` replaces `HashRecorded`; it keeps
  the classes it met without a mask or ring row (`Gaps()`, each once). The value is a 64-bit word hash (FNV-1a's step over
  8-byte words plus an xor-shift), summed per class and folded in ring class order: no object address or map order
  reaches it. game/ has its own `HashScope`; battle/ maps netplay's onto it. The pointer words inside mementos are
  owed to `lab/CoverageAudit`'s discovery run (X6), which the first in-game lab session runs (`CoverageAudit.hxx`).

**As built (C1, `BattleSound`).** Where the code departs from the signatures above, and why:

- `InstallInto(hooks, a, extras, image = MainImage())` takes a `SoundExtraAddresses` (`game/battle/SoundExtraAddresses.hxx`)
  because `BattleAddresses.inc` has no rows yet for the stub callbacks (binder invoke, voice chain, voice and effect
  callbacks), the voice chain's calls (voice event, owner, partner, shared release), the CRI start-time offset and the
  voice human-test patch: OnlineBuild's columns, Community only, 0 for Steam. When the .inc takes them the parameter and
  the file go. The Steam voice component getter is absent, so on Steam `Voices()` is `VoiceSim::Absent`: the cue sheets
  are not read (no stub ends), no voice chain runs and the human test is not patched, as the sidecar's Steam build was.
  The SetCallback, SetPosition and StopCategories hooks are installed only where the callback columns are present.
- `BeginFrame(FrameInfo{frame, fight})` takes the frame a stub records (the GGPO frame once the battle fights, the netplay
  frame count before the first FIGHT). `Sync(confirmedFrame = kAllConfirmed)` takes the frame whose inputs every player has
  when sounds are held; the caller passes `kAllConfirmed` (the hold itself was a dropped trial, R50).
  `SetReplaying(bool)` tells it the frame driver replays (a Play outside a scope then plays nothing). `Restore(slot,
  frame)` also runs the announcer dedupe's `SoundsRestored(frame)`. `SetLog(sink, detail)` replaces `SFXT_SOUND_LOG`
  and `AuditOffline()` is the offline baseline's per-frame call (log only). The hitch timer around `Sync` is the
  caller's.
- Dropped: the `SFXT_SOUND_START_MS` test switch. A voice-chain thunk takes the game function's address as a stack
  argument instead of reading a global.

The effects module (`ember/effects`) is used through its own interface (EMBER_EFFECTS_ROLLBACK.md 6.1):
`std::optional<EffectState> EffectState::Open(const EffectBuild&)`, `void Save(DWORD frame)`,
`RestoreResult Restore(DWORD frame)`, plus `VfxReclaim` and `PresentationActors`. `GameBattle` owns the
`std::optional<EffectState>`; a failed `Open` runs the battle with the game's own tick (logged, visible as fast effects).

### 5.3 `battle/`

```cpp
// battle/GameBattle.hxx: netplay::BattleGame over the game
class GameBattle final : public netplay::BattleGame {
public:
    GameBattle(const game::BattleAddresses& a, game::PadIo& pads, game::BattleSound& sound, game::HudUndo& hud);
    bool Bind(void* system, std::uint32_t seed, std::string* why);   // a new battle System; Extras, Flow, effects
    void Unbind();
    void SetUpdate(game::BattleUpdate* update);           // the update Advance runs inside (one outer frame)
    game::SlotPads PadsFor(const netplay::FrameInputs& in) const;   // machine p -> slot p (1v1)
    std::optional<BattleResult> DecidedResult(int slot) const;      // from the slot's saved time state
    // netplay::BattleGame: PrepareSlots, Save, Load, Advance, InputsIgnored, HashSlot, AfterFrame, StateFailure,
    // KeepImage, DescribeDifference
};

// battle/NetplayBattle.hxx
struct MatchPlan {                                         // from ember/RoomBattle; plain data
    int localSlot = 0;                                     // 0 = P1
    std::uint16_t localPort = 0;
    std::array<std::uint16_t, 2> remotePorts{};
    std::string remoteHost = "127.0.0.1";                  // the library's loopback match ports
    int inputDelay = 2;
    std::uint32_t seed = 0;                                // the same seed VersusLaunch writes into the Setting
};
struct BattleResult { int winnerSide = -1; int roundsWon[2] = {}; int stateFrame = -1; int confirmedInput = -1; };
enum class BattlePhase { Idle, Armed, WaitingForPeers, Running, ResultFinal, Orphaned };
class BattleCallbacks {                                    // implemented by ember/RoomBattle
public:
    virtual ~BattleCallbacks() = default;
    virtual void BattleLoaded() = 0;                       // NotifyRuntimeBattleLoaded
    virtual bool TakeEndpoints(MatchPlan& plan) = 0;       // GetRuntimeMatchEndpoints + ReleaseRuntimePortToGgpo
    virtual void SessionStarted(const MatchPlan& plan) = 0;   // NoteRuntimeMatchStart
    virtual std::uint32_t LocalPrompt() = 0;               // ReadRuntimeMatchInput raw bits
    virtual void ResultFinal(const BattleResult& result) = 0;
    virtual void Failed(std::string_view why) = 0;         // the notice; the battle then leaves (Orphaned)
};
class NetplayBattle final : public game::BattleDriver, public game::FrameEndClient {
public:
    NetplayBattle(GameBattle& game, game::PadIo& pads, game::BattlePatches& patches, BattleCallbacks& callbacks);
    void Arm(const MatchPlan& plan);                       // phase Armed; claims the next Versus battle
    void Disarm();
    void OnSessionSynced();                                // every member's battle has loaded
    void Abort(std::string_view reason, bool left);
    BattlePhase Phase() const;  bool Live() const;
    const RollbackSession* Session() const;               // telemetry for ember (LinkSample, HUD)
    std::uint32_t PromptBits(int side) const;              // from the last synchronised inputs
    // game::BattleDriver
    int Update(game::BattleUpdate& update) override;
    void BattleGone(void* system) override;
    // game::FrameEndClient
    void BeforeLimiter() override;                         // session.Poll()
    double LimiterPeriodMs(double periodMs, double elapsedMs) override;
    void LimiterDone(double periodMs, double frameMs) override;
};
```

Leaving a battle (normally after the result, or `Orphaned` after an abort) is the menus package's
`game::MenuFlow::RequestLeaveBattle(LeaveReason)` (EMBER_VERSUS_RE Q4/Q5, PauseMenu +0x44 = 2); `NetplayBattle` calls it
and keeps driving the battle (neutral input) until `BattleGone`.

**As built (B4/C5), the step and `GameBattle`.** Departures from 2.3, 4.5, 4.8, 5.2 and 5.3, each for a reason:

- **The order** is the state-graft engineer's, each step a `BattleStep` timed for an optional `StepClock` (X12's per-part
  costs): Save = `Mementos` (the key kept in the slot), `Rings` (once per battle), `Extras`, `Flow`, `Stream`, `Sound`,
  `Effects`; Load = `Hold` (`MementosHold`), `FlowBefore`, `RestoreMementos` (inside the HUD's `Rewind`, 4.8),
  `RestoreExtras`, `RestoreFlow`, `RestoreStream`, `RestoreSound`, `RestoreEffects`; `Update` per frame, `AfterFrame` per outer frame. A
  load never reads the spawn clock (E1 puts it back). A failing step latches a typed `GameFailure`; after it no call
  reaches the game. A heap-string scene request (`FlowState::Restore` false) is a failure, not a warning.
- **No `SetUpdate`.** GGPO replays frames inside `ggpo_idle` too, which the frame end's poll calls outside any detour, so
  `game::BattleUpdate` has a public constructor and `GameBattle::Advance` runs `BattleUpdate(system).RunOriginal()` itself;
  `LastUpdateResult()` is what the detour returns.
- **`GameBattle(addresses, GameModules{engine, pads, sound, hud, effects, patches}, LogSink, image)`**: the hook-holding
  modules live for the process and are lent. `Bind(system, seed, why)` binds extras and flow at `kMaxSlots` (the rollback
  window's count) because the session prepares its slots after the bind; `PrepareSlots(n)` then only checks `n` and sizes the
  sound slots and the images. Bind begins the modules' battles and `BattlePatches::BeginNetplayBattle(seed)`; Unbind ends
  them with one `game:` and one `effects:` end line. `ReadLocalPad(slot)` is `PadIo::ReadLocal`; `PadsFor` maps GGPO player
  p to director slot p. The result is the first event of `TakeConfirmedEvent(lastConfirmedInput)` (`battle/InPlaceGames`,
  over `battle/BattleResult.hxx`'s `ResultWatch`): decided by the first saved frame whose teams count the match
  (TeamResults, +0x44 over the battle's start), taken once `IsConfirmedCheckpoint` holds, undone by a load to before it;
  taking it releases the held save (R39). A game played on in place adds its Restart and the next game's result to the
  same stream (EMBER_MATCH_FLOW.md "Rematch in place"). The winner is the
  side with more rounds won since the battle began (+0x50; the "wins" word +0x48 is not used: unverified).
- **One replaying state, owned by `SimFrame`** and handed to the modules (no static probe): `BattleSound::SetReplaying`
  from a load until the next live frame, `BattleEffects::UpdateScope(frame, replaying)` per
  frame. `SimPass` is game/'s own (`game/` may not include netplay/). `SimStep` carries the input director, the frame,
  whether the battle has fought (the sounds' numbering), the pads and the pass.
- **`PadIo`** binds nothing: `ReadLocal(director, slot)` reads through the trampoline and puts the whole E1 window back
  (stricter than FRaccie's `LivePad`, which left the pad words written); `InjectScope(director, pads)` per frame.
- **`BattlePatches`**: R22 item zeroing is always on (items are built before the first update); R25 is found inside
  `patches.suspendStateUpdate` (+0x10A, both exes) and applied per netplay battle; R39 holds the save until
  `ResultFinal` or the battle's end; **R19 stays a hook** (`patches.matchSeed`, writing the room's seed) until VersusLaunch
  writes the Setting; the integrity hook is not here (guests, R63, needed offline too).
- **Hashing**: `HashSlot` is `GameplayHash` over the slot's key, `extras.Image(slot)` and stream; in the Local scope it
  passes a `HashPartSink` (`GameplayHash::Hash`'s optional argument) so `BattleImages` keeps every part's hash for
  `KeepImage`/`DescribeDifference`: memento entries named by class (`RingClassName`), gap regions by their row
  (`ExtraPart`, E1-E9, now on `ExtraRegion`).
- **C5**: the effects files live in `game/battle/` inside `sfxt_game`; `EffectBuild` comes from the address table
  (`EffectBuildFor`); `BattleEffects` owns the pools, `VfxReclaim` and the five hooks (slots 14/15 of
  `objects.vfxContainer`/`objects.vfxActor`, the shared actor update, and register-preserving shims on
  `Lua_Effect_Create` and `DecorFx_EcbDeleter`, whose two trampolines are statics: a naked shim can only jump through
  one). The reclaim holds and the guard trips only inside a simulated frame, so offline battles keep the game's own
  behaviour. `VfxReclaim::BeginUpdate` is `UpdateScope`; `Restored` runs inside `BattleEffects::Restore`, pools or not.
- **Addresses**: the sound module's extra rows (Community only) and the effects module's are in `BattleAddresses.inc`,
  plus an `OFFSET` row kind for the CRI start-time offset; `SoundExtraAddresses` is gone.
- **Tests** (rung R1 extended to the whole stack, no game): `tests/battle/FakeSfxt` is a fight whose `System::Update` and
  `readPads` are hooked functions of a fake exe image. `SfxtBattleGameBattle`: the order, the latch, ignored inputs, the
  confirmed result, `SyncTester` at distances 1..8 (10,000 frames each, random schedules, 16 matches each) and in
  mispredict mode clean, a forgotten extra (E8) caught at distance 1 and named (`Chara::Detail::Actor #0`).
  `SfxtBattleSession` (delays 0 and 2): two sessions over GameBattle through the impaired link, 1,800 frames, every
  confirmed checkpoint equal, the same result, `AfterFrame` once per advanced frame. The in-game order of work is
  `docs/design/EMBER_ROLLBACK_INGAME.md`.

**As built (the in-game lab's second day, 2026-12-03).** What the game taught the core (EMBER_ROLLBACK_INGAME.md Results):

- **The battle's job lists run on worker threads.** `System::Update` hands its pre and post job lists (VfxDelete, VfxPre,
  VfxPost and the rest) to the job scheduler, which runs the jobs of one order key on its worker threads and the
  calling thread at once (IDA, Steam `JobList_RunWithWorkers` 0x7A4EF0). `SimFrame` therefore clears the scheduler's
  worker switch (+0x40 of the singleton, `jobs.scheduler` in BattleAddresses.inc) around every simulated update: the
  jobs then run on the game thread in list order, the same order on every pass and every machine. `BattleEffects` stays
  safe if a reclaim does run on a worker (thread_local reclaiming container, VfxReclaim under a mutex).
- **The Vfx containers' bookkeeping is in no memento.** Their memento is the objects' arena only; the free-slot stack
  (+0x464/+0x864/+0x868), the two live lists, the list toggle (+0x86A), the pending vector and the 48-byte group
  records (+0x8B0) are live. `VfxSlots` saves and puts back the free-slot order and membership (owed reclaims given back
  by their replay); the group records and the list toggle are the next finding.
- **E6 holds the slow motion too** (control words [13]..[15]); **stage effects** forget the pools' older frames
  (`EffectState::ForgetSavedFrames`) instead of turning them off; **the hash** reads the mementos' vectors by value in
  the Local scope (`HashedVector`, element masks) and times itself (`BattleStep::Hash`); **BattlePatches** calls the
  composition's match-start listener (`guests::ResetCaches`, R63).

### 5.4 `ember/` and `lab/`

- `ember/RoomBattle`: implements `BattleCallbacks` over `sf4e::NetplayFacade` (RuntimeEvents); builds `MatchPlan` from
  the room grant; `static_assert(sizeof(netplay::SfxtInput) == sf4e::session::GgpoInputBytes)`.
- `ember/SfxtBattleLink.cxx`: the library `sf4e::Battle` adapter: `Enter` (through `VersusLaunch`, menus package),
  `OnSessionSynced`, `Live`, `Retire`, `Abort`, `Fail`, `ResultHeld`/`ResultScreenShown` = false in this slice,
  `GameResult`, `RematchChoices` from `PromptBits`, `Sample()` from `RollbackSession::LinkState`, `RollbackTotals`.
- `ember/SfxtVerification.cxx`: `MakeBattleVerifier()` over `TakeConfirmedCheckpoint` (section 4.9).
- `lab/SyncTestLab`: a `BattleDriver` running `SyncTester` over `GameBattle` with `LabBot` pads.
- `lab/DevPair`: two copies without a room: `SFXT_DEVPAIR=host|join,<local port>,<remote port>` arms `NetplayBattle`
  with a `MatchPlan` from the environment and a lab Versus launch (picks, stage, seed from the environment).
- `lab/StateDump`: writes a kept image as `class offset hex` lines (FRaccie's format) for `tools/checkpoints.py`.
- `lab/CoverageAudit`: per class, record twice (pointer words) and before/after one update with zero pads (written
  fields) against the memento's coverage; the extras' owners likewise; prints the `HashMasks` data and a coverage report.
- `lab/LabBot`: `BotPads` macros (fireball, DP, hurricane, super, charge, throw, mash), seeded per slot, plus the
  scripted variants R2 needs (idle for time-outs, low-health Pandora, Cross Assault, tag cancels).

**As built (C3, the lab half, 2026-12-03).** Departures from the list above, each for a reason:

- **Who owns battles** is decided once per process, in the sidecar's `ChooseBattleOwner` (src/sfxt/Sidecar.cxx): under
  `SFXT_SYNCTEST` (a lab build, `SFXT_LAB=ON`) none of the sidecar's netcode hooks go in and `lab::InstallSyncTestLab`
  (`lab/LabInstall.hxx`, the one header the sidecar sees: it has its own copies of some core headers) installs the
  core's hooks in one transaction after the port base's. The lab battle is the forced Versus (`TakeForcedBattle`).
- **`SyncTestLab`** is the battle driver and the composition root (section 0 of EMBER_ROLLBACK_INGAME.md, as written):
  every frame `SyncTester::Step` with `LabBot`'s pads for both slots, then `AfterFrame`, the confirmed result, X1/X8
  lines, discovery and screenshot pauses; a mismatch ends the lab's hold of the battle (the game's own update after).
  Depth 0 is `SyncTester`'s own no-check mode (the reference run): one frame path.
- **`LabProbe`** is the `BattleGame` the tester drives (forwarding to `GameBattle`): whole save and load times and the
  X1 census (`game/battle/VfxCensus`, an engine view). **`LabClock`** (a `StepClock`): medians every 600 frames and per
  battle, hitch lines with their parts. **`LabOptions`**: every switch read once (docs/guides/DEV_SWITCHES.md).
- **`StateDump`** also names the differing byte runs of two kept images (`DescribeByteDifferences`); the images keep
  their hashed bytes only in the hunting mode (`SFXT_LAB_BYTES`, `GameBattle::KeepImageBytes`, `BattleImages::Parts`).
- **`CoverageAudit`** tells pointers into the ring's buffer from other per-record words and logs their values, as
  ranges over as many lines as needed (the log cuts a line at 512 bytes).
- `DevPair` is package A3's; nothing of it here.

**As built (A3, 2026-12-03).** Departures from 5.3 and 5.4, each for a reason:

- **`NetplayBattle` reports, the room asks.** No `BattleCallbacks`: the battle owns no library call. `ember/RoomBattle`
  arms it (`Arm(seed)`), hands it this copy's seat (`netplay::Seat`: side, delay, the link to the other fighter) in
  `OnSessionSynced` (`StartSession`), and each outer tick reads its typed `Phase()` (Idle, Armed, Loaded,
  Synchronizing, Running, Finished, Alone), `TakeEvent()` (a game's result, the Restart of a game played on in place) and `TakeEnding()` (Finished, Failed, Left, NotPlayed, and
  whether a session started), which it turns into the runtime's events. The match flow (`TakeLaunchedBattle`,
  `RequestLeaveBattle`) is a `MatchFlow` of two function pointers, the game's in the product and a test's in
  `tests/battle/netplay_battle_test.cxx`. `MatchPlan` is just the seed: the ports and the side exist only once every
  member's battle has loaded.
- **Orphaned is `Alone`**: no session, GameBattle unbound, the game's own update until the System is gone, the match flow
  asked to leave once. After the result the outro steps on under the session; if GGPO holds the battle 30 updates in a
  row, or drops the peer, the other machine has left first and the outro plays on alone (its frames read no input).
- **This machine's pad** is the director's slot 0 as the game reads it on every machine (the launch gives slot 0 the
  first device); GGPO hands it to the side the machine plays. `PadSource` (lab builds: `SFXT_NETPLAY_BOT`, LabBot)
  replaces it for the R3 runs. The library's `Input::AssignToSide` at match binding points menu pad entry 0 at the
  player's device (`SfxtInput::AssignToSide`, the resolution in `src/sfxt/GameDevices`): the device that last moved
  Ember's menu by navigation (`MenuNavigation`: menu keys against the pad's menu buttons, typing not counted), else the
  selected pad. The module remembers the keyboard the game read a press on across frames without one, and adopting a pad
  forgets it; the room's `ReleaseFromSide` restores the entry and the bind re-applies the remembered device. With no
  keyboard press to name, the entry stays as it is and the match plays on. Fast boot's boot-time pick gave the entry a
  pad, and the launch skips the game's title press that would have named the player's device.
- **`battle/BattleStack`** composes the battle hooks and GameBattle once per process as the lab does (the lab keeps its
  own composition for now). **`game/FrameLimiter`** is the frame end's one owner for every battle owner (the overlay's
  fallback draw first); it has no `LimiterSleepMs` (the game layer may not include the library's pacing header): the
  game's own spin waits.
- **`ember/SfxtBattleLink.cxx` is `ember/RoomBattle.cxx`**: the adapter's Battle and the room's side are one class (a
  separate link would forward every member). `SfxtVerification` publishes `NetplayBattle::Checkpoints()` as
  `BattleHashV2` and compares the other player's on confirmed frames; a mismatch ends the fight (`Battle::Fail`).
  Spectators stay off (`caps.spectators` false). Rematch in place is the app's (RoomBattle, GameBattle and the game's own
  Restart: EMBER_MATCH_FLOW.md "Rematch in place").
- **GGPO's assertion handler** is set by `RoomBattle::Install`, into the sidecar's crash channel (`crash: GGPO
  assertion`).
- **`lab/DevPair` is not built**: rooms carry R3 (the private room by copied invitation is scriptable). It is wanted for
  R4's `udp_impair.py` cases, which need a link the tool can sit in; build it with R4.
- **Who drives battles** (`ChooseBattleOwner`): the rollback core by default; `SFXT_SYNCTEST` (lab builds) the lab.
  **The switch-over is done** (after R3 passed at delay 2: 5 matches, 705 of 705 checkpoints equal): FRaccie's netcode
  is deleted from `src/sfxt/Sidecar.cxx` (his GGPO session and callbacks, the F9 pair, his lab and stress checks, his
  pacing, `PatchEffectTick`/`PatchDecorResim`, the old checksum, `SFXT_OLD_NETCODE`) with every file only it used
  (`SidecarSound`, `Hitch`, `System.cxx`'s memento walker, `src/sfxt/net/*` but `VoiceLanguage.hxx`, the sidecar's
  `MementoTable*.inc`); the hang watchdog reads the battle driver's heartbeat (`game::Beat`).

---

## 6. What we take verbatim, re-implement, drop (Q4)

**Verbatim** (copied byte for byte into the new path, FRaccie's MIT notice at the top of each file, his commit hash in
the first commit message). These are data or small header-only modules with unit tests; rewriting them adds risk and
nothing else.

| From `src/sfxt/` | To | Why verbatim |
|---|---|---|
| `MementoTable.inc`, `MementoTable.Community.inc` | `game/` | generated data (RTTI walk), proven on both exes |
| `net/SoundStubs.hxx` (+ its tests) | `game/battle/` | header-only, 495 lines of hard-won behaviour (R44-R48), tested |
| `net/FighterTail.hxx`, `net/ActorTimers.hxx`, `net/MotionTracks.hxx`, `net/RngSeeds.hxx`, `net/ProjectileFacing.hxx` | `game/battle/` | header-only RE facts with tests; each one is a crash or desync fix |
| `net/VoiceLanguage.hxx` | `ember/` (BuildId) | 25 lines |
| `net/FrameProfile.hxx`, `Hitch.{hxx,cxx}`, `AsyncWriter.*`, `Log.cxx`, `LogStamp.hxx` | `game/diag/` | the hitch lines and the off-thread log; no game-state touch |
| Address **values** of `kBuilds`, `OnlineBuild` (the fields in section 10), the effects and Versus RE tables | `game/BattleAddresses.cxx` | the numbers are the verified part; the struct shape is new |
| `Guests*`, `ConsoleColours`, `FastBoot`, `Instance`, `Documents`, `patch/` (fingerprint), `XliveRedirect`, xlive's offline ordinals | port base (PORT_DESIGN) | not rollback; listed for completeness: the port base keeps them |

**Re-implemented** (his logic is the reference and his comments the spec; the shape is ours): `System.cxx`
(`MementoStore`, `BattleObjects`, `HashMasks`, `GameplayHash`), the extras (`BattleExtras`, `FlowState`), `NetSimUpdate`
(`SimFrame`), `ReadPadsHook`/`LivePad` (`PadIo`), `SidecarSound.cxx` (`BattleSound`: the logic moves nearly unchanged, its
two dozen globals become members), the HUD hooks (`HudResync`, since 12-05 `HudUndo`), `PatchProjectileCamera`/`ItemActorCtorHook`/
`SaveRequestHook` (`BattlePatches`), `FrameEndHook` (`FrameLimiter`), the GGPO callbacks, `NetplayFrame`, `Pace`
(`RollbackSession`, `NetplayBattle`, `FramePacer`), the lab (`SyncTester`, `SyncTestLab`, `CoverageAudit`, `StateDump`),
`BotPads` (`LabBot`).

**Dropped**: `DesyncSums`, `BattleTeardown`, `StartGate`, `DelayChoice`, `WorstRift`, `SlotMap`, `SessionLayout`,
`PadPack`, `NetLines`, `BattleNet`, `DirectorOverride`, `BotIdle`, `HudFollow` (absorbed), `PatchEffectTick` and
`EffectTickHook` (the effects module), `PatchDecorResim` and `ActorUpdateHook` (replaced by `PresentationActors`),
`MatchSeedHook` (room seed in the Setting; **its `guests::ResetCaches` call moves to the guests module's own MatchStart
hook**), the intro lock and `RingValidCount`, the legacy pair (`g_netMode`, F9 menu, ports 7000/7001), `WatchAddresses`
in player-reachable code, `StressCheck`, `ProjLog`, `NetSession`, `OnlineBattle*`, `ReplayIO` extras, the
`SFXT_SOUND_HOLD` trial, and about 60 of the `SFXT_*` switches (the lab's go into one `DevOptions` struct read once).

---

## 7. Verification ladder (Q5)

Every rung runs on the Linux laptop alone: the SFxT clang-cl x86 cross build (same toolchain as `cross-sf4.sh`), Proton,
the Community exe, `SFXT_DOCUMENTS=instance` for two copies. Take the laptop guard lock before the first heavy step and
release it after the last (`~/ai/ram-lock run "<why>" -- <cmd>`); display runs use `~/ai/model-mode.sh off` first and
`on` after. No root, so latency comes from three sources, none of which needs it:

- **GGPO's own test hooks** (in the pinned fork, `udp_proto.cpp`): environment `ggpo.network.delay=N` delays each
  datagram by 2N/3..N ms on send, `ggpo.oop.percent=P` holds back P % of datagrams up to 10N + 1000 ms (reordering).
  Set per copy with `env 'ggpo.network.delay=60' ...`; it applies to the GGPO socket only, which is exactly the path
  under test.
- **`tools/udp_impair.py`**, a user-space UDP proxy between two loopback ports (per direction: delay, uniform jitter,
  loss every Nth, reorder window, a scripted outage), the Python twin of the library's `Proxy` in
  `src/tests/ggpo_delay_rollback_test.cxx`. `DevPair` points each copy's remote port at it.
- **In-process**, for R1: the library test's proxy pattern pumped between ticks, plus the library's
  `degraded-connection` policies test unchanged.

Logs every rung reads: `net: 15 s:` window lines, `rollback:` load/resim counters, `checkpoint: <frame> <hash>`, the
`hitch:` lines, `sound:` measure lines (`scripts/e2e/Measure-Sounds.ps1` logic moved to `tools/`), `eva:` lines from the
effects module.

| Rung | What | How | Acceptance |
|---|---|---|---|
| **R1** unit | `RollbackSession`, `SavePool`, `CheckpointLog`, `FramePacer`, `SyncTester` over `MockBattle` (SFV's MockFighter with switchable bugs) | ctest in the cross build under Wine (`ember-ctest`); two sessions in one process over the in-process proxy | (a) `SyncTester` distances 1..8, 10,000 frames each: 0 mismatches on the correct mock; **every** injected bug class found at distance 1 and named by region. (b) two sessions, delays {0,2}, proxy 25 ms + 10 jitter + drop 1/17, 3,000 frames: every confirmed checkpoint equal on both, ≥ 200 rollbacks, deepest ≤ 8, 0 aborts. (c) abort inside save, load and advance: session closed after the call, no callback after close, GGPO frame-count assert never fires. (d) disconnect at frame 500: `Failed` within 8.5 s. (e) pacer: rift +3 converges under 1 frame in 40 s with both signs applied. Under 60 s total. |
| **R2** in-game synctest | one copy, `SFXT_SYNCTEST=<N>,<seed>[,mispredict]`, lab Versus with `LabBot` on both slots, 3 rounds x 99 s | runs per character set: Ryu/Ken (fireballs), Dhalsim, Cody (knife), Vega (claw, mask), Guile, Kazuya/Heihachi, Raven, Yoshimitsu, Poison, Rolento, Mega Man, Pac-Man, Toro, Kuro, Cole; scripted variants: time-out (idle bot), Pandora (low-health script), Cross Assault, tag cancels, supers/Cross Arts | 0 `Local` mismatches over **100,000 checked frames per depth set** (N = 1..8 random schedule; plus N = 8 mispredict); **every** variant reaches KO, round end, next round and match end; `eva: orphans 0`, effect pools' peak within 2x a no-rollback baseline; frame time ≤ **12 ms** at N = 8 (hitch lines); save ≤ 0.15 ms and load ≤ 0.25 ms median; no crash, no `extra: ... left live` beyond the known words |
| **R3** two copies, loopback | `DevPair` host/join on 127.0.0.1, delays 0 and 2, `LabBot` on each side's own slot, effects restore on | 20 matches per delay | **frame-0 peer hash equal** in every match; **every** confirmed checkpoint equal (about 600 per match); both report the same `BattleResult` on the same state frame; both reach the main menu; sound measure: real sounds cut before 60 % of length within 5 points of the offline baseline; no sound for a taken-back frame lasts over 3 frames; screenshots around 10 hits per match: full spark animation, projectile trails survive a mispredicted hit (effects experiment 8); HUD bars follow every tag |
| **R4** impaired link | as R3, with `ggpo.network.delay=60`, `ggpo.oop.percent=5` on both, then `udp_impair.py` 90 ms ± 15, loss 1 %, reorder 3 | 10 matches each; plus fault cases | 0 checkpoint mismatches; deepest rollback ≤ 8; held frames < 2 % of frames; no disconnect; a 6.5 s outage (`udp_impair.py --outage 6.5`) resumes; a 9 s outage ends the match on both within 8.5 s with the disconnect notice and both leave to the main menu; `kill -9` of one copy: the other leaves within 9 s, no crash for 60 s after |
| **R5** pacing | two copies, `SFXT_LIMITER_SKEW_PPM=+5000` on one (a developer switch that lengthens its limiter period 0.5 %), delay 2, 20 ms each way | 3 matches, then the same with the skew on the other copy | rift EMA under 1 frame within 20 s and stays under 1.5; **both** copies log `slowedMs > 0` and `spedUpMs > 0`; the faster copy's applied shifts are negative (shortening works); rollback frames per side within 40:60 over the run; no frame ever runs past the period + 1 % because of a shift (limiter lateness stays 0) |

**As built (R1, A1/A2).** GGPO's clocks are real (handshake retries, quality reports, the disconnect timer), so the
session tests run in real time but tick every 4 ms, four times the game's rate: a 25 ms link is then about 6 frames
away, which keeps rollbacks frequent and 3,000 frames near 13 s. (b) runs twice, both machines at delay 0, then both at
2. A control case (`desync`) makes one copy drift from frame 1,000 and requires the checkpoints to differ from 1,020
on, so (b)'s equality is not vacuous. (c) is one test of three matches (a refused save, a failed load, an `Abort` from a
replayed frame); "no callback after close" is checked as "the game is never called again". (d) also checks the HUD's
reading 3 s into the silence (warning on, countdown between 3 and 6.5 s). (e) runs on simulated time with a 40 ms-old
view of the other side's advantage. Tests: `tests/netplay/netplay.cmake`, `SfxtNetplay*`.

Order: R1 needs no game. R2 before any two-copy run (it finds missing state in minutes and has the best diagnostics).
R3 at delay 0 is the first two-copy gate (rollbacks every frame). R4 and R5 after.

---

## 8. Work packages (Q6)

Three lanes, one engineer each; files never shared between packages; every package ends with its own test. Sizes are
new or moved lines, tests included. "Opus" marks the packages that need design-level care; the rest are bounded.

**Waits on other branches:**

- **Baseline** (`ember/port`, another engineer, in progress): the online stack deleted and a tree that builds. Every
  package that compiles against the game (all of lane B, C1, C2, C5, A3, the lab half of C3) starts from it.
- **Effects** (`ember/effects`): `EffectState`, `VfxReclaim`, `PresentationActors`. C5 wires them; until then
  `GameBattle` runs with the game's own effect tick (fast effects, sync unaffected) and the `PatchEffectTick`-free path.
- **Menus** (`VersusLaunch`, `MenuFlow`: PORT_DESIGN M3 W3): `BattleLaunch`, `RequestLeaveBattle`. A3's two-copy test
  uses `DevPair` with the lab launch until then.

| Pkg | Lane | Files | Depends on | Test | Lines | Care |
|---|---|---|---|---|---|---|
| **A1** netplay core | A | `netplay/{SfxtInput,BattleGame,SavePool,RollbackSession*,CheckpointLog}`, `tests/netplay/{MockBattle,rollback_session_test,checkpoint_log_test,save_pool_test}` | library only: start now | R1 (b)(c)(d) | 1,900 | **Opus** |
| **A2** pacing | A | `netplay/FramePacer.*`, `game/FrameLimiter.*`, `tests/netplay/frame_pacer_test` | library only for the pacer; `FrameLimiter` needs the baseline | R1 (e); limiter in R5 | 600 | Sonnet |
| **A3** one battle | A | `battle/NetplayBattle.*`, `ember/{RoomBattle,SfxtBattleLink,SfxtVerification}`, `lab/DevPair.*` | A1, B4's `GameBattle` header, baseline | R3 (with DevPair), then R4 | 1,500 | **Opus** |
| **B1** addresses and hooks | B | `game/{BattleAddresses,HookSet,CodePatch,BattleDriver}.*`, the memento tables | baseline | a boot test: every address checked by its vftable or prologue on both exes, one transaction commits | 900 | Sonnet |
| **B2** the state graft | B | `game/battle/{BattleObjects,MementoStore,BattleExtras,FlowState}.*` + the verbatim `net/*.hxx` | B1; X1 (spawn clock) answered in its first lab run | `tests/game/battle_extras_test` (synthetic memory: live words, owners gone), then R2 at N = 1 | 1,500 | **Opus** |
| **B3** hashing | B | `game/battle/{HashMasks,GameplayHash}.*`, `lab/CoverageAudit.*` (discovery mode) | B2 headers | `hash_masks_test` (synthetic), discovery run on 3 battles, masks committed | 800 | Sonnet |
| **B4** the step and `GameBattle` | B | `game/battle/{SimFrame,PadIo,BattlePatches}.*`, `battle/GameBattle.*` | B2, B3, C1, C2 headers | R2 N = 1..8 on Ryu/Ken | 1,100 | **Opus** |
| **B5** coverage audit | B | `lab/CoverageAudit.*` (coverage mode), an RE note per class in `docs/design/` | B2, B3; IDA on the private copy | the audit report: every memento class's update-written fields vs its memento; the 18 globals read one by one; each gap either a new extra (with a synctest proof) or cleared | 600 + RE | **Opus** |
| **C1** sound | C | `game/battle/{BattleSound.*,SoundStubs.hxx}`, its tests moved | baseline | existing SoundStubs tests; R3 sound lines | 800 (mostly moved) | Sonnet |
| **C2** HUD | C | `game/battle/HudResync.*` (since 12-05 `HudUndo.*`) | baseline | R2 tag-cancel variant: bars follow every tag | 300 | Sonnet |
| **C3** synctest | C | `netplay/SyncTester.*`, `tests/netplay/sync_tester_test`, `lab/{SyncTestLab,StateDump,LabBot}.*` | `SyncTester` now (library only); the lab half after B4's header | R1 (a); R2 is its in-game run | 1,200 | Sonnet (port of SFV's) |
| **C4** tools | C | `tools/{udp_impair.py,rollback-run.sh,checkpoints.py}`, the laptop run recipes | none: start now | a self-test of the proxy against two `nc -u` ends; `checkpoints.py` on two fake logs | 600 | Haiku |
| **C5** effects wiring | C | the calls in `battle/GameBattle.cxx` (`Save`/`Load` steps 6/7, owned by C5 once B4 lands), removal of every effect switch | `ember/effects`, B4 | effects experiments 3-8 inside R2/R3 | 100 | Sonnet |

Order and parallelism:

```text
now:            A1, C3 (SyncTester core), C4, A2 (pacer)          -- no game needed
baseline:       B1 -> B2 -> B3 -> B4;  C1, C2 in parallel with B2; A2 (limiter)
B4 done:        C3 lab half -> R2;  A3 -> R3 -> R4;  B5 starts on R2's first findings
effects branch: C5 -> R2/R3 again with the pool restore
all merged:     R5; then one build, one run of R2-R5 (AGENTS.md: one build after all merges), thermo-nuclear review
```

Each package runs the thermo-nuclear review on its diff before it merges (AGENTS.md section 4), in the background.

---

## 9. Open questions (Q7)

| # | Question | Why it matters | Cheapest answer |
|---|---|---|---|
| X1 | What does accessor slot 19 return, and does it advance exactly once per `System::Update` (hitstop, KO freeze, super freeze, round restart)? **Statically answered by B2 (2.2 As built): ActorMediator slot 19 = Input::Detail::Director +0x58, ++ once per substep, frozen by pause bits, 0 at RoundStart; key hi = clock - 1. The lab run confirms the size of the residue (spawns outside the substep).** **Lab, 2026-12-03 (desktop, N = 1, Ryu/Guile v Ken/Dhalsim, up to 67 fight frames): the clock +1 per running update, `stamped-after 0` at every save, `dangling 0` after every restore; no residue seen yet (EMBER_ROLLBACK_INGAME.md Results).** | R13: the frame key's high word and the Vfx born-after rule; also tells whether the sidecar's `{frame, 0}` killed every Vfx object on every restore (a second cause of "effects end right away") | lab, 20 lines in B2: log `SpawnClock()` per update and the count of Vfx objects `Container::vf7` kills per restore, under `{frame,0}` and under ours, over one round with supers |
| X2 | Is System slot 0 (S 0x830950) the deleting destructor, and its Community address? | `BattleGone` hook | IDA (private copy): one decompile; `port_by_signature.py` |
| X3 | Which code resets the memento keys at a round restart, and when relative to the Fight scene? **Answered by B2 (2.2 As built): every object's slot 5 at the start of the System::Update after DirectorMediator slot 16; ids to {-1,-1}, rings kept.** **Lab: the clock goes back (`N -> 1`) in an update after which the key saved just before is still held: the rings' reset is not in that same update. Harmless while ignored inputs keep loads off those frames.** | proves no load can target a frame before it (R15) | lab log of `RingsDeepEnough`/key `mementoable` going null per update across a round end; or IDA xrefs to `ClearKey` (S 0x477F50) |
| X4 | Do both copies reach the first Fight frame on the same GGPO frame when GGPO steps from frame 0? | R33: no local intro, no StartGate | R3 log line `flow: first Fight at frame N` on both copies, 20 matches; on any difference, keep `StartGate` as the fallback and open an RE item for the intro's timer |
| X5 | Does any thread but the game thread touch Eva during fight frames with the render thread off? | R41: pool restore safety | the effects module's experiment 1 (thread ids on `EmEffect` vf5/vf6/vf10/vf12). **Lab, 2026-12-03: yes: the battle's job lists (VfxDelete, VfxPre/Post) run on the job scheduler's worker threads; SimFrame now runs simulated updates' lists on the game thread (5.3 As built, second day).** |
| X6 | Per-class memento words that hold the memento's own buffer pointers | `HashMasks` correctness without recording twice | B3 discovery mode: record each object twice into scratch keys at battle start, list differing words. **Answered 2026-12-03: four battles, 17 classes; own-buffer words and entry-owned std::vectors (with their allocators) masked; the container's padding found by the synctest (HashMasks.cxx).** |
| X7 | Uncovered fields: base actor +0x50..+0x60, +0xA4..+0xB4, +0xB8, +0xBC; the 18 globals; `0x1335688`, `0x133568C`, `0x1335A10`, `0x1336218` | R65 | B5: before/after-update diff against the memento coverage; IDA one function per global |
| X8 | Does `System::Update` ever run more than one substep (control +0x54 [8], [9]) in a Versus battle? | one GGPO frame = one update | log the two words once per battle. **Lab: [8] 1, [9] 1 in every battle so far (one substep per update).** |
| X9 | SFxT's Auto input delay bands | delay choice | R4 runs at 30/60/90 ms one way, delays 1..4: the smallest delay with rollbacks ≤ 4 deep |
| X10 | Pacing gain for SFxT (1/120 as SF4, or more) | R36 | R5 with 1/120, then 2/120 if the rift needs over 30 s |
| X11 | Which input the battle's pause request reads (menu pads or battle word) | Start in `SfxtInput` | EMBER_VERSUS_RE Q6: press Start for 3 s in R3 with the menu mask on and off |
| X12 | The real save, load and hash costs per frame | the budget in 2.2 | R2's hitch lines with per-part timers. **Lab, 2026-12-03:** desktop N = 1 save median 0.068 ms, load 0.116 ms; a depth-8 frame 6.0-6.5 ms (9 updates 4.5-5.0, 9 Local hashes 0.7-0.8, 9 saves 0.3-0.4, the load 0.1); Proton (laptop, one copy) 9-11 ms, saves 0.10, loads 0.14. Inside the budget; the integration's two-copy 135-269 ms steps are not the core's (see EMBER_ROLLBACK_INGAME.md) |

---

## 10. Address table

Addresses the rollback core uses; all go into `game/BattleAddresses.cxx` (values verbatim, FRaccie's notice).

| What | S | C | Source |
|---|---|---|---|
| `Battle::Detail::System::Update` (slot 3) | 0x831140 | 0x82BF50 | kBuilds |
| System primary vftable / slot 0 | 0xE3ED1C / 0x830950 | 0xE39CEC (delta guess) / to port | [IDA] / BATTLE_INPUT |
| Input director readPads (thiscall D) | 0x828520 | 0x823330 | kBuilds |
| `Input::Director` / `Input::Detail::Director` vftables | 0xE3EFEC / 0xE3F034 | 0xE39FBC / 0xE3A004 | BATTLE_INPUT |
| `GameMementoKey::Initialize` (eax key; mementoable, n) | 0x47E1E0 | 0x47E800 | [IDA], sig 24 |
| `GameMementoKey::FindById` (esi key; id) | 0x47E2E0 | 0x47E900 | [IDA], sig 16 |
| `GameMementoKey::ClearKey` | 0x477F50 | 0x4786A0 | [IDA] (B2: the Community callee of every director's slot 4) |
| Input director slot 10 (the clock's ++ and the native record) | 0x828C10 | 0x823A20 | [IDA] B2 |
| ActorMediator slot 19 (the spawn clock) / DirectorMediator slots 16, 26 | 0xB63B40 / 0xB60070, 0xB5FC30 | 0xB5EF20 / -, - | [IDA] B2 |
| Ring reset at a round restart (every actor's / director's slot 5) | 0x832EC0 / 0xB61BA0 | 0x82DCD0 / 0xB5CF80 | [IDA] B2 |
| `Battle::Flow::Main::Fight` vftable | 0xE3E4AC | 0xE3947C | [IDA] B2, RTTI |
| `Chara::Detail::Actor` slot 6 / slot 7 (key at +0x3704) | 0x8D8430 / 0x8D1C40 | to port | [IDA] |
| `Vfx::Impl::Container` slot 7 / slot 11 | 0x87BAE0 / 0x87C960 | 0x876910 / 0x877790 | [IDA], effects doc |
| Memento vftables (51) | `MementoTable.inc` | `MementoTable.Community.inc` | generated |
| `Time::Director` / `Chara::Detail::Actor` / `Eva::EmRandom` vftables | 0xE3F2C0 / 0xE3512C / 0xE34F84 | 0xE3A290 / 0xE300FC / 0xE2FF54 | kBuilds |
| EmRandom singleton seed (sim stream) / EmEffect's seed (not swapped) | 0x1331994 / 0x11D01F8 | 0x132B76C / 0x11C9FF8 | kBuilds |
| Fighter `ActionComponent` getter | 0x47E910 | 0x481290 | kBuilds |
| Voice component getter | not ported | 0x4FC680 | OnlineBuild (Community only) |
| Scene machine exit (esi) / enter (thiscall) | 0x832570 / 0x832390 | 0x82D380 / 0x82D1A0 | kBuilds |
| HUD change / refresh / cancel swaps / cancel events | 0xBB9440 / 0xBB7230 / 0xBB9940 / 0xBB8110 | 0xBB4820 / 0xBB2610 / 0xBB4D20 / 0xBB34F0 | kBuilds |
| Sound Actor play / stop / playing / cue / dtor | 0x881870 / 0x881120 / 0x880410 / 0x880320 / 0x49B0C0 | 0x87C6A0 / 0x87BF50 / 0x87B240 / 0x87B150 / 0x49B7D0 | kBuilds |
| Sound Actor restore (skipped) | 0x8812D0 | 0x87C100 | System.cxx |
| Sound SetCallback / SetPosition, cue sheet registry | not ported | 0x87B050 / 0x87AFE0, 0x11CAE58 | OnlineBuild, SoundStubs.hxx |
| Frame end (thiscall, float) / limiter (esi = frame end `this` - 0x5D8) | 0x577510 / 0x56C380 | 0x577000 / 0x56BEF0 | kBuilds / [IDA], sig 16 |
| Save request (thiscall impl, flag) | 0x8029E0 | 0x7FD7E0 | kBuilds |
| `ItemActor` constructor | 0x85BD00 | 0x856B20 | kBuilds |
| Projectile `SuspendState` slot 6 (camera clamp, patched by pattern) | 0x886F90 | by pattern | ROLLBACK_STABILITY 4c |
| `Battle::ReplayIO` global (idle assertion) | 0x11CD638 | 0x11C7430 | BATTLE_INPUT |
| Eva manager (effects module) | 0x11D0158 | 0x11C9F58 | effects doc |

Layouts used (offsets, verified as cited): `GameMementoKey` (section 2.2); System +0x14 actors, +0x1C directors, +0x24
flow machine, +0x54 pause object; flow machine +0x20 state, +0x38 pending, +0x74 request; Match director +0x9C bit 16
(round running), +0x1E4 freeze latch; time state +0x74 team vector (0x304 per team), +0x1F4, +0x200, +0x208..+0x3CC,
+0x4C8..+0x504, team +0x40..+0x80 (+0x44 matches played, +0x50 rounds won); input director +0x2C pads, +0x4C..+0x54
masks, +0x58 frame, +0x88 mode, +0xB4 rings; limiter +0x5F0..+0x728 (section 4.7).
