# SFxT online: rollback stability and 2-4 player frame sync

Status: analysis of 2026-11-11 (Beta 6). Evidence is marked **[verified]** (read in code, IDA or a log),
**[inferred]** (follows from verified facts) or **[open]** (not yet looked at).

## 1. How the netcode is layered

- **Default xlive** is a 31 KB stub **[verified]**. The game's own netcode (VDP over UDP :1000, channel 3
  input records, XSession/XSockets/XNet through GFWL) runs on top of it. Fight uses its own mode-2 rollback
  (up to 15 frames ahead, last-value prediction); intro, KO and between rounds use mode 1, a lockstep handshake
  (BATTLE_INPUT.md §1, §5).
- **Our xlive** implements the 113 imports (XLIVE_API.md): offline sign-in, sessions through the room and bridge
  (Iroh or direct IP), QoS and sockets.
- **GGPO swap point** is the input director's remote mask `D+0x54`, zeroed by the round-reset hook
  (C 0x823040), plus mode forced to 1 (C 0x823600). The online director then behaves like the offline one and
  never predicts. Input comes from GGPO through the pad-read hook (BATTLE_INPUT.md §7.1, §7.2).
- **Frame step** is the game's own `Battle::Detail::System::Update` (S 0x831140), driven by
  GgpoSave/Load/Advance.

## 2. Why SF4 Ember is more stable [inferred]

USF4 has a complete memento system that the game built for its own purposes, so Ember drives something that
already covers its state. SFxT's mementos cover most of the sim but not all of it. Every desync found so far
has been a field with no memento, patched in the sidecar one at a time:

| Found | Gap | Where fixed |
|---|---|---|
| 2026-10-24 | x87 precision differs between live and resim (origin math, 1 ULP) | NetSimUpdate fixes cw 0x027F |
| 2026-10-24 | Post-KO flow scene timers, Time director round data (+0x1FC..+0x504), team vector | extra state, InFight() gating |
| 2026-10-24 | Motion region AC+0x5C0..+0xEB0, scene machine +0x38/+0x74 | extra state, MotionRefs |
| Beta 5 | Projectile timers not rolled back | Beta 5 |
| Beta 6 log | **One `Projectile::Actor` is one frame ahead on one peer** (see §4) | **open** |

Each fix is correct, but the process is reactive: a new character, move or system finds the next gap in front
of players.

## 3. Static audit of globals reached from `System::Update` [verified, IDA]

Script: `D:\sfxt-re\analysis\battle_globals.py` (output `battle_globals.json`). Reachable set: direct calls
plus virtual calls resolved over the vftables of the simulation namespaces (Chara, Projectile, Input, Action,
Match, Team, AI, Time, Field, Flow, Decor, Camera, ...). 4686 functions, 1407 reached only virtually, 654
globals in `.data` written.

- Most are CRT start-up or `static` init guards (`if (!(g & 1)) { ...; g |= 1; }`), harmless across a rollback.
- After removing init-once statics and CRT, **18 globals** are written by one function and read by another.
  Most belong to the memento registry itself (`GameMementoKey::ClearKey` readers of `0x11C7834`, `0xF828D4`,
  `0xF829BC`), the audio/particle managers (`0x11D0158`, `0x11D1058`, `0x11D1080`, `0x11D10AC`) and the CRT.
  None looks like gameplay state on first reading.
- **Conclusion:** the sim keeps its state in objects, not in globals. The remaining desync surface is object
  fields that mementos skip, not `.data`. This matches the history in §2. **[open]** The 18 should still be
  read one by one in the decompiler, and the reader/writer filter I used is crude (it also drops a few
  Coordinator/Projectile globals written and read in the same function, e.g. `0x1335688`, `0x133568C`,
  `0x1335A10`, `0x1336218`, which are worth a second look).
- `0x11CFCE8..0x11CFD1C`, `0x1336358` (GemControlComponent) and `0x1334D90..0x1334DE0` (per-character
  `UniqueControlComponent`) are single-function and look like cached pointers or tables. **[open]**

## 4. Beta 6 desync, battle 2 frame 880 [verified, Bugsink]

Both peers' dumps (issue `b796063a`, events `4d647041` and `05b70579`):

- Inputs for frames 850-879 are identical on both peers.
- 55 of 56 objects are byte-identical. The only difference is the first live `Projectile::Actor`: age counters
  `+0x53E`/`+0x542` read `0x2F` on one peer and `0x30` on the other, with position `+0x10` (7.478 vs 7.574)
  and speed-like `+0xA0` (3.493 vs 3.553) one tick apart, and a flag at `+0x38` (1 vs 0).
- `Projectile::Detail::Manager` is in the memento table but **blanked from the checksum** (`System.cxx:245`),
  so a wrong spawn frame only shows up later, in the Actor.
- The dump keeps 30 frames of input, so the spawn (~frame 833) was cut off. Fixed in this branch: ring 64->128,
  window 30->90 (`Sidecar.cxx:1391`, `:1413`), not built or tested.
- **[open]** The cause. Hypothesis: a projectile spawned or advanced during a resimulated frame gets a different
  first-tick age than on the first pass (spawn frame off by one, or one extra update).

## 4b. Projectile memento audit, first pass [verified, IDA on fix11.i64 (Community)]

Script/outputs: `D:\sfxt-re\analysis\proj_*.py|txt`. A projectile's memento is three records laid end to end
(`Detail::Actor` vf0_o84 = 240 B + `ActionComponent` 1072 B + the nested object at its `+0x414` + `VisualComponent` 16 B).

- `Detail::Actor` record (C 0xB53910) adds to the base actor's `+0x0C..+0x50`: `+0xB4`, `+0xC0..+0x100`, `+0x100..+0x110`,
  three words behind the state pointer at `+0x110`, `+0x118..+0x12C`. The sidecar adds `+0x60..+0xA4` (ActorTimers).
- **Not recorded and not saved by the sidecar** (candidates): actor `+0x50..+0x60`, `+0xA4..+0xB4`, `+0xB8`, `+0xBC`.
  `+0x130..+0x144` is the `GameMementoKey` ring itself (the registry), not sim state.
- The Beta 6 dump difference (memento offset ~1342, age counters `0x2F` vs `0x30`) lies past the 240 B actor record
  and past the 1072 B component record: it is in the **nested object's record, which is recorded and restored**. So the
  counters are not a missing memento; they advance on a different frame on one peer.
- **Next:** name the nested class (`ActionComponent +0x414`), find what steps its age (it follows the `+0x78` expired flag
  of the timer block, which the sidecar saves), and check the order of save, restore and the extras in a resim that crosses
  the spawn frame.

## 4c. Frame 880 reproduced [verified, 2026-11-11]

- **Real network (DEV + test PC, 90 ms / 15 ms jitter / 1 % loss, Ryu mirror, bots throwing fireballs in 3 of 4 macros,
  `SFXT_ROOM_FIREBALLS`):** 2 of 9 runs desynced, both in battle 2: frame 550 and frame 1720. Identical inputs, 1 of 56
  objects differs: the `Projectile::Actor`, memento `+0x538/+0x53C` counters (`0x20` vs `0x21`, `0x3B` vs `0x38`), actor
  `+0x60` (position, one step apart), `+0xA0` and the flag `+0x34`. **The peer with more rollbacks has the larger counter**
  (866 vs 780, 1129 vs 1018): the projectile is stepped once too often per resim, not spawned on the wrong frame.
- **Single-PC lab (`SFXT_LAB`, Ryu/Ken, same bots):** reproduces in about a minute: first differing resim frame 81, 630,
  903, 1308. The resim of one frame from a restored state steps one projectile one movement step differently (position
  `+0x60` off by one step, toggle `+0x88` flipped = an odd number of timer advances).
- **Ruled out:** the sidecar's saved timer block missing its object after a restore (extras are keyed by address; logged
  every miss, none occurred).
- **Mechanism found (lab, `SFXT_PROJLOG=1`, hooks on the base actor's timer step C 0x887DB0 and the projectile
  ActionComponent update):** the diverging update is the projectile's **last one**. At the same frame the live run steps
  the projectile's timeline (`ActionComponent` vf7 runs, `Engine::Impl +0x30` advances) and it stays in `SuspendState`;
  the resim's projectile is already in `DeadState`, so the engine step is skipped (`Projectile::Detail::Actor` update
  guard `state->vf4() != 4`, Steam sub_B54210). The resim kills the projectile one frame earlier than the live run. Pre-state
  (actor timers, position, `Engine::Impl`, state object) is identical going in.
- **Why:** `SuspendState::vf6` (Steam 0x886F90) and `AliveState::vf6` (0x8871D0) are the off-screen death test. They clamp
  the stage bounds (`sub_88D0A0`, default -10..10) to the camera: `+0xA0` of a view struct (the camera x) +/- twice a screen
  constant (`off_F8A7B8`), and kill the projectile when it passes them. The camera (`Director@View`) is **read by
  gameplay**, but `GameplayStates` blanks it as render state ("a resim does not reproduce"): in every first-diff the lab
  reports 30-34 differing bytes in its floats (`+0xC..+0x40`) after a resim, while the Vfx containers match. A camera
  that differs by a few ULP moves a projectile that is near its bound across it one frame sooner or later. That is rare,
  which is why only 2 of 9 two-PC runs hit it, and it is why the peer with more rollbacks has the older projectile.
- **Ruled out:** the saved timer block missing after a restore (no misses); the Time scales (`+0x1B4..`, identical live
  and resim); the unrecorded `Engine::Impl +0x60..+0xC4` (differs in hundreds of benign calls); the Time scales read by
  `sub_B53570` (identical).
- **Fix (option 2):** `PatchProjectileCamera()` (Sidecar.cxx) turns the `jz` after the view struct is fetched in
  `SuspendState::vf6` into `jmp`, so the death test uses the stage bounds alone, the same on every peer. It is found by its
  bytes and applied when a netplay battle starts; `SFXT_PROJ_CAMERA=1` keeps the game's own test.
- **Result:** lab, fireball bots, same build: 3 of 3 control runs (patch off) diverge, 0 of 4 with the patch (900-1400
  checks each). Two PCs over 90 ms / 15 ms jitter / 1 % loss, Ryu mirror: 2 of 9 runs desynced before, 0 of 8 after
  (500-1300 rollbacks per side). 8 runs alone would miss a 22 % rate 13 % of the time, so the lab A/B carries the proof.
- **Camera in the checksum:** still blanked. Gameplay reads it nowhere else that the lab has shown; if another reader
  turns up, the same dump (`render Director@View` in the lab's first-diff output) shows it.
- **Other failure seen, not rollback:** 3 of 8 runs ended with 1 of 2 battles over because one machine did not return to
  the game's lobby within 90 s after match 1 (`room: the match still waits: not in the game's lobby after 90 s`).

## 5. Frame sync with 2-4 players [verified in code, quality [inferred]]

- GGPO players are **machines, not slots** (BATTLE_INPUT.md §7.2): input is `u16 pad[4]`, each machine fills
  its own slots, and the synchronised pad is the OR across machines. 1v1, 2v2 with 4 machines, and 3-4 humans
  on 2-3 machines all fit GGPO's 4-player limit.
- **Delay** (`DelayChoice.hxx`): `clamp(1 + (medianRtt + 16) / 34, 2, 4)` over the **worst** link, one delay
  for every fighter. At 174 ms RTT the formula gives 6.6 and is clamped to 4.
- **Pacing** (`WorstRift.hxx`): Ember's `PacingController` is fed the pair with the largest rift (the peer this
  machine is furthest ahead of). When behind everyone it takes the smallest catch-up.
- **Desync detection** (`DesyncSums.hxx`): each peer's final sum is compared on its own after `kFinalLag = 12`
  frames, so a member that leaves blocks nobody.

Weak spots:
1. **Delay cap 4 is below the one-way latency at intercontinental ping.** 87 ms one way is about 5 frames, so
   the rest is prediction. Waldo's Chile-USA run had 100-190 rollbacks per 15 s with delay 4 and 0 held frames.
   The CPU is not the limit (slowest frame 5-20 ms).
2. **One delay for the worst link penalises every pair.** In a 4-machine room, a single far player forces the
   cap on everyone. GGPO has one local frame delay, so per-link delay needs either a per-peer input latency
   shim or room-level region grouping. **[open]**
3. **Pacing follows only the single worst rift.** With 3 remotes, the other two links can drift while the
   worst one is stable. **[open]** Needs a multi-peer test with different RTTs per link.
4. **Spectators** are not paced on and are fed through GGPO (BATTLE_INPUT.md §7.4). **[open]**

## 6. Plan

1. **Make the next desync decisive:** longer input window (done), and add the projectile Manager and the
   `Time` director scales to the dump even though they are blanked from the sum.
2. **Reproduce frame 880** with the single-PC lab: projectile character, rollback landing just after the spawn,
   compare first pass and resim for `Projectile::Actor +0x53E/+0x542`.
3. **Object coverage audit** [not started]: for each memento'd class compare the fields its update writes
   with the fields its memento records. Needs the memento record sizes (runtime `vt[0]()`) and a
   decompiler pass per class. This is what closes the "reactive" gap; start with Projectile, Chara
   Coordinator, Time director, Team.
4. **Automated lab sweep:** all characters x scripted move sets, resim against resim, hardware watch for
   attribution, as a nightly job.
5. **Delay and pacing for long distance and 3-4 players:** measure Waldo's log at delay 5-6, then raise the
   cap with a prediction-depth guard; test a 3-machine room with different RTTs per link.
6. **Sound** (voices cut in matches): `SoundStubs.hxx` copies Ember's stub design, so the "pushed out of a full
   category" counts in the log are expected. A local-play voice problem is outside that path. Needs a
   listening repro, not log analysis.
