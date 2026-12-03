# Ember effects under rollback: reverse engineering and design

Status: static reverse engineering only, 2026-12-03, two passes (sections 0 to 7, then 8; the modules of section 9 are
unit-tested, not wired). Nothing here was run in the game. Where section 8 answers an open point of sections 1 to 6, 8
wins. Every claim is either backed
by a Hex-Rays decompile or disassembly in the Steam database (summarised under each question), by the sidecar's
own source, or marked **inference** / **not verified**. Sibling document: `EMBER_VERSUS_RE.md` (same conventions).

Scope: the defect seen in a two-copy test at input delay 0 (rollbacks on almost every frame): projectile and hit
effects look wrong, and "when they hit sometimes it ends right away". Questions 1 to 6 of the brief: the effect
stack, what the game's own mementos cover, the exact failure, the USF4-parity design, risks and experiments, and
an implementation outline.

The two sidecar patches under discussion (`src/sfxt/Sidecar.cxx`):

- `PatchEffectTick` / `EffectTickHook`: skips the Eva per-effect tick (S 0x767930) while `g_resimulating`.
- `PatchDecorResim` / `ActorUpdateHook`: skips `XG::SFTK::Actor::vf1(dt)` for every actor whose RTTI name holds
  "Decor" and "@Battle@SFTK" while `g_resimulating`. That test also matches `DecorFx::Detail::Actor`.

Both have A/B switches already: `SFXT_EFFECT_RESIM=1` and `SFXT_DECOR_RESIM=1` keep the game's behaviour.

## 0. Method and builds

| Build | Link time | File | Used for |
|---|---|---|---|
| Steam (S) | 0x515E967B | `D:\sfxt-re\steam-unpacked\SFTK.exe.unpacked.exe` | IDA database `SFTK.exe.unpacked.exe.i64`. All decompiles below |
| Community (C) | 0x515E88D7 | `D:\sfxt-re\community\SFTK.exe` | byte matching only; not opened in IDA |

Addresses are VAs at the preferred base 0x400000. How each Community address was matched ("Match" column):

- **table**: the pair is already in `Build` (`System.cxx` `kBuilds`), `MementoTable.Community.inc` or a comment
  in the sidecar.
- **sig N**: unique hit of `D:\sfxt-re\tools\port_by_signature.py` with an N-byte window.
- **cmp a/b**: candidate at the neighbouring functions' delta (the Eva block is S - 0x550, the Vfx block S - 0x51D0,
  the DecorFx block S - 0x4BD0), scored with `D:\sfxt-re\tools\compare_at.py` over 64 / 160 bytes.
- **imm**: the address is an immediate in a matched function (the instruction bytes were compared side by side).
- **slot**: a vftable entry read at the same slot in both builds, pointing at an already matched function.

IDA session: the lock `D:\sfv-re\ida.lock` was taken, the database opened without auto-analysis, closed with save,
and the lock deleted. Names and comments added to the Steam database: `EmEffectEcb_Tick` (0x767930),
`EmEffect_GlobalCtor` (0x780AD0), `EmEffect_GetInstance` (0x780BD0), `EmEffectRuntime_IsFinished` (0x765EF0),
`EmEffectEcb_ctor` (0x7672B0), `EmEffectEcb_InitFromResource` (0x767C10), `EmEffectEcb_ReleaseNodes` (0x766D40),
`EmEffectPools_CreateNode` (0x7669E0), `EmEffectEcb_Integrate` (0x767400), `EmEffectEcb_Draw` (0x767DE0),
`EmEffectEcb_StopEmission` (0x766D00), `EmEffectPool_Init{Ecb_F0,Node_50,Element_120}` (0x585DD0/0x585E50/0x585ED0),
`Vfx_Container_ctor` (0x87D7E0), `EmTraceEngine_GlobalCtor` (0x77E8A0); comments at 0x87BAE0, 0x49EDE0, 0x86FFC0,
0x86FB30, 0x767930, 0x780980.

## 1. The effect stack (Q1)

### 1.1 The Eva effect manager and its pools

SFxT has one process-wide `XG::Eva::EmEffect` object (the USF4 `EmEffectManager` equivalent), built lazily by
`EmEffect_GlobalCtor` and returned by `EmEffect_GetInstance`. `XG::EvaApp::vf9` (application init) sizes its pools
through `EmEffect::vf2` with counts **{256, 1024, 2048}**, the same as USF4. The pools are allocated once and live
for the process (`EmEffect::vf3` frees them, called only from the destructor).

Manager layout (S 0x11D0158 / C 0x11C9F58; from the ctor, `vf2`, `vf5`, `vf6`):

| Offset | Meaning | Evidence |
|---|---|---|
| +0x00 | vftable (S 0xE4CA24 / C 0xE47884) | ctor |
| +0x04, +0x08, +0x0C | pool counts {256, 1024, 2048} | `vf2` copies its argument there |
| +0x10 | effect pool (`EmEffectEcb`, 0xF0 bytes each) | `EmEffectPool_InitEcb_F0` |
| +0x28 | node pool (0x50 bytes each) | `EmEffectPool_InitNode_50` |
| +0x40 | element pool (0x120 bytes each) | `EmEffectPool_InitElement_120` |
| +0x58, +0x5C, +0x60 | live-effect list: next, prev (sentinel links, self-referencing when empty), count | ctor, `vf5`, `vf6` |
| +0x64, +0x68 | node allocator: pointer to the node pool, pointer to the element pool | ctor (0x11D01BC = &+0x28, 0x11D01C0 = &+0x40) |
| +0x6C, +0x84 | critical sections of the node and element pools | ctor; taken in every alloc and free |
| +0x9C | `Eva::EmRandom` (seed at +0xA0): each new effect's seed | `vf5` calls its vf3 |
| +0xA4..+0xD4 | view parameters set every frame | `vf15` |
| +0xD8 | critical section of the effect pool and the live list | `vf5`, `vf6` |
| +0xF0 | "pools made" flag | `vf2`, `vf3` |

Each pool is 24 bytes (USF4's are 32): `{+0 heap block, +4 elements, +8 free stack, +0xC capacity, +0x10 used,
+0x14 peak}`. The heap block holds `capacity * size` bytes of elements followed by `capacity` free-stack pointers,
so **free stack == elements + capacity * size** for every pool, a self-check a runtime can make. Alloc pops
`freeStack[used++]` (returns null when `used == capacity`); free does `freeStack[--used] = p`. So the free slots
are exactly `freeStack[used .. capacity)`; the first `used` entries are stale values, not the live set.

Memory per pool: 256 x 0xF0 = 61,440 + 1,024; 1024 x 0x50 = 81,920 + 4,096; 2048 x 0x120 = 589,824 + 8,192.
**Total 746,496 bytes (729 KiB).**

Object types:

- **`EmEffectEcb`** (one effect instance, 0xF0, vftable S 0xE4D744 / C 0xE485B4): +0x04/+0x08 live-list link,
  +0x0C flags, +0x14 resource (asset data), +0x30 world matrix, +0x70 step in frames and +0x74 step in seconds
  (default 1/60; set by `Ecb::vf14`), +0x80 its own `EmRandom` (+0x84 seed, +0x88 points at it), +0xD4 the
  manager's node allocator, +0xD8/+0xDC node list, +0xE0 node count. Built in place by `EmEffectEcb_ctor`, filled
  by `EmEffectEcb_InitFromResource` (one root node per resource entry).
- **Nodes** (0x50, base `EmEffectRuntime`; nine concrete types 0x100..0x103 and 0x200..0x204: the emitters
  `EmEffect{Omni,Directional,Circle,Surface}Emitter` and the particle types `EmEffect{Sprite,SimpleSprite,Plane,
  Line,Model}Particle`; `EmEffectPools_CreateNode` switches on the type): +0x0C flags (bit 3 = finished), +0x20
  resource node, +0x24 the allocator, +0x28 one element (the emitter's state block), +0x2C and +0x38 element lists
  (live particles), +0x40..+0x4C child node list.
- **Elements** (0x120): emitter state blocks and particles. They hold positions, matrices, timers and list links.

The node vftable (OmniEmitter, S 0xE4D7EC) has 18 slots: dtor, child init, release children, child init, flags,
update children, ..., `vf14` init emitter state, `vf15` emission timer, `vf16` emit, `vf17` draw. Every one was
decompiled or sized: none serializes state (section 2.3).

Sword trails are a second, separate engine: `XG::Eva::EmTraceEngine` (S 0x11CFFA0 / C 0x11C9DA0, pools {32, 128,
2048, 4096}), used only by `Vfx::Impl::TraceVisualComponent`. The effect tick patch does not touch it.

### 1.2 Who creates, ticks, stops, destroys and draws effects

Every user reaches the manager through its global; the 30 cross-references to S 0x11D0158 are the complete list.

"sim" in the Thread column means reached from the battle update (`System::Update`), which FRaccie's `g_resimulating`
gate on the tick shows for the tick; for the other rows it is **inference** from the call paths, and 5.3 has
evidence that some thread other than the battle's also creates effects.

| Caller | Calls | When | Thread |
|---|---|---|---|
| `Vfx::Impl::ParticleVisualComponent::vf5` (spawn) | `EmEffect::vf5` create | a Vfx object is spawned (`Vfx::Impl::Container::vf11` pops a pooled object) | sim |
| `ParticleVisualComponent::vf9` (age) | `Ecb::vf14` step | every sim update: `elapsed += dt` (16.16 frames), Eva step = that delta, alive while `elapsed <= resource+0x34` | sim |
| `ParticleVisualComponent::vf15` (tick) | `EmEffect::vf10` -> `EmEffectEcb_Tick` | every sim update; returns "effect empty" when the Ecb has no nodes left | sim |
| `ParticleVisualComponent::vf16` | `EmEffect::vf8` stop emission | the owner ends the effect early | sim |
| `ParticleVisualComponent::vf17` (release) | `EmEffect::vf6` destroy | the Vfx object is killed (`Vfx::Impl::Actor::vf11`) | sim |
| `ParticleVisualComponent::vf4` (draw) | `EmEffect::vf12` -> `EmEffectEcb_Draw` | draw pass, writes the Eva draw context's command buffer (S 0x1334FB0 +0xA30) | **not verified** (section 5.3) |
| `DecorFx::ParticleComponent::vf3` | `Ecb::vf14` (dt, 60.0), `EmEffect::vf10` tick | every decor actor update, transform from a decor model's bone | sim |
| `DecorFx::VisualComponent::vf4` | `EmEffect::vf12` draw | draw pass | **not verified** |
| DecorFx factory (S 0xB562D0 / C 0xB51720) | create; deleter S 0xB55C70 = `EmEffect::vf6` | decor build; **inference**: at stage load only | **not verified** |
| `DecorFx::Detail::Actor::vf13` via S 0xB11B40 | `EmEffect::vf8` stop | decor events | game |
| `EvaApp::vf9` / `vf10` | init / free pools | process start / end | main |

Who is behind the Vfx objects: fighters (`Chara::Detail::VFXTargetComponent`), projectiles
(`Projectile::Detail::VFXTargetComponent`), hits and supers. The HUD, `Vfx::PostEffectActor` and the `ColorFade`
component do not use `EmEffect` (no reference). There is no `Battle::Effect` user of the manager.

`EmEffectEcb_Tick` (the function `EffectTickHook`'s byte pattern finds; its only caller is `EmEffect::vf10`):

```c
if (ecb->nodeCount) {                       // +0xE0
    build the update context from +0x70 (step), +0x74, +0x78, +0x7C, the matrix, the EmRandom;
    apply the transform argument; EmEffectEcb_Integrate(ecb);   // velocity/drag of the whole effect
    for each root node n: n->vf5(ctx);                           // update; emitters emit, particles age
        if (EmEffectRuntime_IsFinished(n)) { unlink; lock pool CS; n->vf0(0); push n to the node pool; }
}
```

So **a tick frees pool memory** (finished nodes, and the node updates free dead particles to the element pool).
A skipped tick also skips those frees.

### 1.3 The Vfx layer (what owns an Eva effect in battle)

`XG::SFTK::Battle::Vfx::Impl::Container` (vftable S 0xE3A3EC / C 0xE353BC, constructed by `Vfx_Container_ctor` from
`Vfx::Impl::Manager::vf3`) keeps a fixed pool of Vfx objects (`Vfx::Impl::Actor`, vftable S 0xE39F34 / C 0xE34F04):

| Container offset | Meaning |
|---|---|
| +0x464 | 128 slots of `shared_ptr<Object>` (8 bytes): the pooled objects, used ones first (a stack) |
| +0x864 / +0x866 / +0x868 | used (short) / peak / capacity: 128, halved or quartered by the factory |
| +0x86C..+0x874 | a vector of pending objects (walked by `vf22` / `vf23`) |
| +0x87C, +0x888 | two `std::list<shared_ptr<Object>>` of live objects (heap nodes) |
| +0x898 | critical section (spawn, `vf22`, `vf23`) |
| +0x8C0 | the container's `GameMementoKey` (ring of 20 or 50, made by `vf6`, searched by `vf7`) |
| +0x8D8 / +0x8DC | the **arena**: one 16-aligned malloc of `capacity * objectStateSize`, sliced per object at construction |

Each object's own state words point into its arena slice: `actor+0x58` -> spawn frame id (`vf12` set, `vf13` get),
`actor+0x5C` -> alive word (`vf14` set, `vf15` get), and the particle visual's `+0xE0` -> elapsed frames. The
object's own memento has the same layout (`Vfx::Impl::Actor` memento record S 0x87DD20: `{vft, alive, spawn id,
component A state, visual state}`), so **inference**: the arena holds every object's state in memento form, and
the container saves all of it with one copy.

`ParticleVisualComponent` (vftable S 0xE3A8DC) holds the Eva handle: +0x104 resource index (-1 = none), +0x108 the
`EmEffectEcb*`, +0x10C a `shared_ptr` control block for it with a no-op deleter (S 0x449850).

Lifecycle of a Vfx object, from the decompiles:

1. Spawn: `Container::vf11` (S 0x87C960) pops the next slot under +0x898, calls the object's start, which calls
   `ParticleVisualComponent::vf5`: release the old Ecb (`vf17`), `EmEffect::vf5` create, store at +0x108.
2. Every sim update: `vf9` ages it, `vf15` ticks the Ecb.
3. Death: the alive word goes to 0. `Container::vf14` (S 0x87B720, the per-frame reclaim) calls `vf15` (+0x3C) on
   every listed object; for each dead one it calls `vf11(0)` (kill, which releases the Ecb: **inference** that this
   always reaches `ParticleVisualComponent::vf17`), unlinks it and pushes its slot back.
4. Draw: `Vfx::Impl::Actor::vf2` draws the visual component only while alive.

## 2. What SFxT's own mementos cover (Q2)

### 2.1 The memento table

`MementoTable.inc` (generated from RTTI) lists exactly these presentation classes: `Vfx::Impl::Actor`,
`Vfx::Impl::Container`, `Vfx::PostEffectActor`, `ColorFadeComponent`, `Light::SourceComponent`,
`Projectile::Detail::VisualComponent`. **No `DecorFx`, `Decor` or Eva class has a memento.**

`System::RecordAll` / `RestoreAll` walk the System's two object maps. The lab reports about 56 objects
(ROLLBACK_STABILITY 4), and `GameplayStates` blanks `Container@Impl@Vfx`, so the containers are in the maps;
the pooled Vfx actors (up to 128 per container) are not (**inference** from the count). Their state is saved through
the container's arena.

### 2.2 What the Vfx mementos copy

| Memento | Size | Record | Restore |
|---|---|---|---|
| `Vfx::Impl::Container` (subobject +0x54) | `(arenaSize + 23) & ~15` (S 0x87B6A0) | memcpy of the whole arena (S 0x87B640) | `Container::vf7` (S 0x87BAE0, slot 7): **first** kills every listed object whose spawn id (`vf13`) is greater than the restored frame id (`vf11(1)`, unlink, slot back, which releases its Ecb), **then** memcpys the arena back (S 0x87B600) |
| `Vfx::Impl::Actor` (+0x54) | 32 + component A size + visual size (S 0x87E170) | alive, spawn id, component A (`vf7`), visual (`vf24`) | refuses unless the saved spawn id equals the live one; on failure `Actor::vf7` (S 0x87DB90) sets alive = 0 |
| Particle visual (base `Vfx::VisualComponent::vf24/vf25`, S 0x49EDE0 / 0x49EE10) | 8 | **one dword: elapsed frames** | that dword |
| Object visual (`ObjectVisualComponent::vf24/vf25`) | 16 | three words through +0xE0, +0x110, +0x114 | the same |
| Trace visual (`TraceVisualComponent::vf25`, S 0x86E630) | 8 | elapsed | elapsed, then **seeks the EmTraceEngine trail by the delta** (`vf7` of the trail with `restored - live` as a float) |

The copies are exact: the container copies `+0x8DC` bytes into a buffer rounded up to 16, so there is no overrun of
the kind USF4 needed `VfxObjectMemento.hxx` for (USF4 copied one dword past each 0x500-byte object).

**None of them reaches the Eva effect.** The particle visual's memento saves its age and nothing of the
`EmEffectEcb` it owns: not the emitters' timers, not the particles, not the Ecb's random seed, not even the handle.
The trace visual is the only one that touches Eva state on restore, and it moves the trail forward or back by a
time delta rather than restoring bytes.

### 2.3 No saveState / loadState pair exists in SFxT's Eva

USF4's Eva has `EmEffectEmitterNode::loadState` (USF4 0x74D930, allocates from the element pool unchecked) and
its save twin, which the battle's effect mementos call. **SFxT has no equivalent**:

- `EmEffect` vftable: 21 slots (dtor, init pools, free pools, ..., create, destroy, stop, tick, draw, view
  parameters, ...). All decompiled. None serializes.
- `EmEffectEcb` vftable: 23 slots; the non-trivial ones are matrix setters (`vf7`, `vf11` build a matrix from a
  quaternion), flag and step setters, the node visitor (`vf20`). None serializes.
- The node vftable (18 slots, shared base `EmEffectRuntime` plus the per-type init/emit/draw): no routine reads a
  byte stream or allocates from the element pool outside the emit and child-init paths.
- No string in the image names a save, load, snapshot, rewind or seek of effect state (the only "seek" strings are
  CRI audio's).

So nothing in SFxT can call such a pair, the replay viewer included: Eva effects only move forward. This is the
key finding: **SFxT's battle rollback design for effects is "kill what was born after the target frame, rewind the
Vfx objects' ages, re-simulate", and the Eva state of every effect born before the target frame is left as it
is.** The native rollback (the game's own netplay) therefore re-ticks those effects during its replays, which is
the "too fast" behaviour FRaccie saw; its rollbacks were rare enough that it did not show.

## 3. The exact failure (Q3)

Setup: a fireball P with its trail T (a Vfx object spawned when P was created, long before), hits on frame H and
spawns a hit spark S (a Vfx object with a particle visual of duration L frames). Input delay 0: every frame N, GGPO
restores frame R = N - d and replays d frames (d = 1..7). Evidence is the code in sections 1 and 2; the timing of
when sparks spawn and die is **inference** until the lab trace in section 5.4 confirms it.

### 3.1 With `PatchEffectTick` (today)

1. **Frame H (first run, often on a prediction).** `Container::vf11` spawns S; `ParticleVisualComponent::vf5`
   creates Ecb E1. The live tick runs: E1 has had 1 tick.
2. **Frame H+1, restore to R <= H.** `RestoreAll` reaches `Container::vf7`: S was born after R, so it is killed;
   `vf17` destroys E1 (its nodes and particles go back to the pools). The arena is copied back.
3. **Resim R..H.** Frame H spawns S again (the hit still happens), with a new Ecb E2 from a new seed (the manager's
   `EmRandom` was not rewound). Each resim frame runs `vf9` (S's elapsed advances: the Vfx object's life is right)
   and `vf15`, whose tick is **skipped**. E2 has 0 ticks.
4. **Live frame H+1.** E2 gets its first tick. It should have 2.
5. **Frames H+2 .. H+d.** Steps 2 to 4 repeat while R <= H: every frame the spark is destroyed, re-created with a
   new seed and ticked once. On screen it sits on its first frame (and flickers with the new seeds) for d frames.
6. **Frame H+d+1, R > H.** S survives the restore: `Container::vf7` keeps it, the arena copy puts its elapsed back
   to R. Its Ecb is at age 1 and keeps getting one tick per live frame, so from here on **its Eva age is d frames
   behind its Vfx age**.
7. **Frame H+L.** S's elapsed passes its duration (`vf9` returns false), it dies, `Container::vf14` reclaims it and
   destroys its Ecb **at Eva age L - d**. The last d frames of the spark (usually the burst and fade) never play;
   a spark with L <= d + 1 shows only its first frame and vanishes: "it ends right away".

A second way the same symptom appears, the mispredicted hit: the first run of frame H uses a predicted input that
lands the hit; the corrected input does not (a jump, a block). On H, P dies, T's alive word goes to 0, and
`Container::vf14` reclaims T and destroys its Ecb in that frame. On the restore to R < H, P is restored alive by
its memento and the arena copy writes T's alive word back to 1, but T is no longer in the container's lists and
nothing re-spawns it (**inference**: P's VFX target component spawns its trail once, at creation). **The fireball
flies on with its effect gone.** The patch does not cause this one; the game's design does, and no tick policy can
fix it (section 4.3 can).

### 3.2 Without the patch (the game's own behaviour)

Effects born inside the replayed span are killed and re-created, and the resim ticks them from age 0: they come out
right. Effects born before R (the trail T, auras, the stage's DecorFx crowd and scenery effects) are not rewound
and are ticked again for each replayed frame: **d + 1 ticks per displayed frame**. That is the "ran several times too
fast" FRaccie measured (hit sparks that survive past R vanish early, the background races). The decor actors'
own updates (motions, material scrolls) have no memento either, so they also ran d + 1 times per frame.

### 3.3 Summary

| Effect | Native (re-tick) | `PatchEffectTick` (skip) | Needed |
|---|---|---|---|
| Born in the replayed span | right | late by d, tail cut, flicker | right |
| Born before R, unchanged in the span | d + 1 times too fast | right | right |
| Born before R, stopped or killed in a mispredicted frame | lost | lost | revived |
| DecorFx (born at load) | d + 1 times too fast | right (also skipped by the decor patch) | right |

Neither tick policy can be right for both of the first two rows at once. The state has to be saved and restored.

## 4. Design: effect state saved and restored with each frame (Q4)

### 4.1 Option (a): the engine's own save/load

Not available: section 2.3. Writing a serializer per node type ourselves means re-implementing nine node types'
state layouts from the decompile, with the same allocation hazards USF4 hit. Rejected.

### 4.2 Option (b): raw snapshot and restore of the Eva pools

**What is saved, per frame** (taken in `GgpoSave` right after `RecordAll` / `RecordExtra`, i.e. the state before the
frame's update):

| Part | Bytes |
|---|---|
| The three free stacks (`freeStack[0..capacity)`) | 1,024 + 4,096 + 8,192 = 13,312 |
| Per pool `used` and `peak` | 24 |
| Live list header (+0x58, +0x5C, +0x60) | 12 |
| Manager `EmRandom` seed (+0xA0) | 4 |
| Every **live** slot's bytes (live = not in `freeStack[used..capacity)`), in slot order | 0xF0 per live effect, 0x50 per live node, 0x120 per live element |

**Restore** (in `RestoreFrame`, after `RestoreAll` / `RestoreExtra`, so after `Container::vf7` has killed the objects
born after R): write the free stacks, counts, list header and seed back, then copy each saved live slot back to its
slot. Slots free in the snapshot are left as they are (the game never reads a free slot; see 5.5).

Both run with the three Eva critical sections held, in the game's own order: +0xD8 (effects), then +0x6C (nodes),
then +0x84 (elements). `EmEffect::vf5` takes +0xD8 and then the node lock inside it, so this order cannot deadlock
against a spawn on another thread.

**Why a byte copy is self-consistent.** The pools are fixed arrays made at boot that never move. Every pointer
stored in pool memory points into pool memory (list links, child lists, the node's element, the Ecb's own
`EmRandom`), at the manager (the list sentinel at +0x58, the allocator at +0x64: fixed addresses), at asset data (the
resource pointers +0x14 and +0x20: loaded before the fight and alive until it ends; **inference**), or at vftables.
Restoring the whole live set together with the free stacks and the list header restores every one of those
pointers to a state that existed. What remains is the pointers **into** the pools from outside:

- `ParticleVisualComponent +0x108` (and its control block +0x10C) in each Vfx object;
- `DecorFx::ParticleComponent +0x14` in each decor effect.

They are right after a restore only if the set of owners, and which Ecb each owns, is the same at R as now. Section
4.3 makes that true for Vfx; section 4.5 for DecorFx.

**What must not be rolled back:** the critical sections, the pool headers' heap/elements/free-stack pointers and
capacities (never written after boot, so they are not in the snapshot), the view parameters at +0xA4 (rewritten each
frame), the EmTraceEngine (sword trails; its memento seek already handles it), and anything on the GPU side. The
pools hold no D3D objects (**inference**: the draw path copies from elements into the Eva draw context's command
buffer at S 0x1334FB0; elements keep no COM pointers). Section 5.5 has the check.

**Memory.** Full pools are 746,496 bytes, so a full copy per frame for a ring of 16 frames is 11.4 MiB. The
live-only copy costs 13,352 bytes of fixed data plus 0xF0 x effects + 0x50 x nodes + 0x120 x elements. A busy frame
(64 effects, 400 nodes, 1,500 particles) is about 15 + 31 + 422 KiB = 481 KiB; a quiet one well under 100 KiB
(**not measured**; section 5.4 logs the real peaks). Bound it by preallocating 16 slots of the full-pool size once
per battle (no allocation on the sim thread) and copying only live slots into them. The time cost is a memcpy of at
most 729 KiB per save and per restore: tens of microseconds.

**Ring length.** GGPO keeps `GGPO_MAX_PREDICTION_FRAMES + 2` = 10 saved states (8 + 2; value taken from USF4's
`GGPO_LIFECYCLE.md`, the same fork; **not verified** here). The sidecar's own rings are indexed `frame % size`
(`g_padRing` 128). Use **16** (a power of two, at least the deepest restore + 2) and refuse a restore whose frame is
not in the ring.

### 4.3 Vfx liveness: defer reclaim inside the rollback window

A pool restore alone breaks the moment an effect ends inside the replayed span: `Container::vf14` reclaims the dead
object and destroys its Ecb on frame D (R < D <= N); the restore brings the Ecb back as live in the pools at R, but no
object points at it any more. It is never ticked, drawn or destroyed again: an orphan. With rollbacks on every
frame, every effect end leaks one Ecb and its nodes, and the 256-effect pool runs dry within a minute
(**inference** from the counts).

The fix keeps dead objects in the container until no restore can reach their death:

- Hook `Container::vf14` (vftable slot 14: S 0x87B720 / C 0x876550). While it runs, the Vfx actor's alive getter
  (slot 15: S 0x49BE40 / C 0x49C650, `mov eax,[ecx+5Ch]; mov eax,[eax]; ret`) answers "alive" for an object whose
  death frame is younger than the ring (16 frames). The death frame is noted the first time the getter sees 0 for
  an object.
- The dead object is not updated or drawn (`Actor::vf2` checks alive) and keeps its Ecb.
- On a restore to R, `Container::vf7` still kills everything born after R (it does not use the getter), and its
  arena copy puts the alive word of a deferred object back to 1 if it was alive at R. The object is updated again in
  the resim, its Ecb is restored by 4.2, and if the corrected timeline kills it again, it dies again on the same
  frame. **The mispredicted-hit case of 3.1 now revives the fireball's trail.**

Cost: up to 16 frames' worth of deaths occupy extra container slots. A container made with 32 slots that spawns
many short effects could fill and refuse spawns (`Container::vf11` returns null). Section 5.4 logs peak occupancy.

Two paths are not covered by the hook and must be checked: the `VfxDelete` message handler (S 0x5304B0, registered
by `Container::vf3`, not decompiled) and `Container::vf23(1)` (kills everything: battle end). If `VfxDelete` unlinks
at once, it needs the same deferral.

Safety net (lab-checked to stay at zero): after each restore, walk the live-effect list; any Ecb no Vfx particle
visual and no DecorFx component points at is an orphan. Log it once per battle with its count and destroy it with
`EmEffect::vf6`, so a gap in the deferral shows in the log instead of as pool exhaustion.

### 4.4 The tick and the patches

With 4.2 and 4.3, a resim starts from the effects as they were at R and re-runs every tick: effects born in the span
are re-created and ticked from age 0, effects born before R are ticked from their R state, and the Eva step follows
the corrected timeline's time scale (it comes from the Vfx object's elapsed delta in `vf9`). **`PatchEffectTick` and
`EffectTickHook` are deleted.**

The manager seed is restored with the pools, so a re-created effect draws the same seed as its first run and looks
the same (no flicker).

### 4.5 Decor

Two kinds of actors match today's decor test:

- **`Decor::Detail::Actor`** (the crowd and scenery models): `MotionComponent`, `MaterialMotionComponent`,
  `ModelComponent`, `VisualComponent`, `LightTargetComponent`, `CollisionComponent`, `ReactionComponent`,
  `RemixComponent`. `ReactionComponent::vf3` (S 0x890090) is a state machine over its own flags (+0xC4), timers
  (+0xBC, +0xC0) and its own motion and visual components; `CollisionComponent::vf3` only prunes expired weak
  references. Nothing found writes fighter or gameplay state, no decor class is in a memento or the checksum, and
  FRaccie's lab checks stay in sync with decor skipped. **Running decor models on live frames only is correct for
  them:** they never run fast and never desync. The cost is cosmetic: a reaction started by an event of a
  mispredicted frame (a crowd cheering a hit that was rolled back) is not undone, and whether an event re-sent in a
  resim reaches a skipped decor actor is **not verified**. Saving decor actors would need raw copies of objects full
  of `shared_ptr`s and containers with no memento to model them on; not worth it for presentation.
- **`DecorFx::Detail::Actor`** (the stage's Eva effects): once the pools are restored, these **must** run in the
  resim. If they were skipped, each frame would rewind them d frames and advance them one: they would freeze. Their
  update is a function of the Eva state and the bone of a decor model; the model is not rewound and keeps its live
  pose during the resim, which is the right pose. So DecorFx re-ticks from its R state and comes out right.

**`PatchDecorResim` is therefore replaced, not deleted**: a typed "presentation actors run on live frames only"
policy that names `Decor::Detail::Actor` by its vftable from the build table (no per-call RTTI string search), and
does not include `DecorFx`. It belongs with the frame driver (one owner), not as a free function in `Sidecar.cxx`.

DecorFx effects are safe in the pool restore only if they are created at stage load and not during the fight
(otherwise a restore could free an Ecb a DecorFx component still holds). EffectState hooks the DecorFx factory
(S 0xB562D0 / C 0xB51720) and its deleter (S 0xB55C70 / C 0xB510C0): a call during a fight frame disables the pool
restore for the battle with one log line.

### 4.6 Compared

| | (a) engine save/load | (b) pool snapshot + deferred reclaim | (c) per-effect "born in this resim" tick |
|---|---|---|---|
| Exists in SFxT | no | yes (raw memory) | yes (a tick hook) |
| Effects born in the span | - | right | right |
| Effects born before R | - | right | right while unchanged |
| Stopped or killed in a mispredicted frame | - | right | lost |
| Same seeds on replay | - | yes | no (flicker) |
| Patches deleted | - | `PatchEffectTick`; decor narrowed | neither |
| Cost | - | <= 729 KiB copied per save; 11.4 MiB reserved | a set of Ecb pointers per resim |
| Main risk | - | other-thread Eva use; orphans | none new; still wrong in rare cases |

**Recommendation: (b).** It is the USF4-parity mechanism SFxT allows: the effect state is part of the rollback state,
and the resim ticks everything normally. Option (c) (tick an Ecb in a resim only if it was created after the restore)
is a 40-line stopgap that fixes the delay-0 hit-spark symptom; build it only if section 5's first experiment shows
the pools are used from a second thread during fight frames, which would block (b) until that thread is understood.

## 5. Risks, unknowns and experiments (Q5)

### 5.1 Pool exhaustion

USF4's `loadState` read an unchecked alloc. Here the restore writes counts and free stacks that existed together, so
it cannot over-allocate. Exhaustion can come only from orphans (4.3) or from the deferral holding slots. Checks:
the orphan count after each restore (must be 0), and the pools' peaks (+0x24, +0x3C, +0x54) and each container's
peak (+0x866) logged at battle end, compared with a no-rollback baseline.

### 5.2 Memento overruns

The Vfx mementos SFxT already restores copy exactly their sizes (2.2), unlike USF4's `VfxObjectMemento`. The
container's `GameMementoKey` ring is 20 or 50 deep: a deep rollback whose re-saves evicted the target frame makes
`FindById` return null, and `Container::vf7` then **kills the born-after objects but skips the arena copy**. The pool
restore must not run against a half-restored container: before restoring the pools, check each Vfx container's key
holds the frame (as `System::HasId` does for the Time director), and refuse the effect restore with a log line if not.

### 5.3 Threads

- **Evidence of a second thread:** the BETA13 note in `System.cxx` says the manager's `EmRandom` is drawn "from a
  thread outside the battle as well (lab run 20261119-0844: every other-thread write, all inside the swapped
  window)". Only `EmEffect::vf5` draws it, so some thread creates Eva effects while a fight frame runs. Which one,
  and whether it is a battle job or a menu/HUD/loader, is **unknown**. The pool critical sections exist, so the
  engine expects concurrent spawns.
- **The draw:** `ParticleVisualComponent::vf4` records into the Eva draw context's command buffer, which suggests
  recording on the game thread and execution on the render thread (**inference**). If recording ran on the render
  thread instead, it would race every sim update and every restore already today, and a restore would need the
  render thread held.
- **"Faster display"** (no render thread) is the configuration where both questions disappear; it is the A/B control.

### 5.4 Experiments on the rig

All in the single-copy lab first (`SFXT_LAB`, forced rollbacks every frame at depth N, fireball bots via
`SFXT_ROOM_FIREBALLS`), then the two-copy Proton run on the laptop (take the laptop guard lock first; display runs
need `~/ai/model-mode.sh off`). Every log line is lab-only and off the checksum.

| # | Question | Experiment | Proof |
|---|---|---|---|
| 1 | Which threads touch Eva during a fight | Hook `EmEffect::vf5/vf6/vf10/vf12` and `ParticleVisualComponent::vf4`; log once per (function, thread id, caller module offset, inside `GameUpdate` or not) | `eva: thread vf5 tid=%lu in-update=%d caller=+0x%x`. (b) is safe if every vf5/vf6/vf10 call during fight frames is on the game thread inside `GameUpdate` and every draw is outside any restore |
| 2 | DecorFx effects made only at load | Same hooks, caller in the DecorFx factory | no `vf5` from S 0xB562D0 / C 0xB51720 after the first FIGHT |
| 3 | Spark lifetimes today | Per Ecb: born frame and whether in a resim, ticks received, death frame, Vfx elapsed at death; L/R/M flags as in the `pu:` lines | `eva: ecb %p born f=%d R ticks %d died f=%d vfx %d`. Today at depth 7: ticks = vfx - 7 for sparks born near a hit; with (b): ticks = vfx for every Ecb, and the histogram of (ticks, vfx) equals a depth-0 baseline of the same bot script |
| 4 | Background speed | Count `EmEffectEcb_Tick` calls per DecorFx Ecb per displayed frame, net of restores (the Ecb's step accumulator compared with the live frame count) | `eva: decor net steps/frame 1.00` over 600 frames at depth 7; today with both patches off it reads d + 1 |
| 5 | Restore consistency | After each restore: free stacks have no duplicates, live list count == walked count, every visual's +0x108 is a live Ecb, orphans == 0 | `eva: restore f=%d live %u/%u/%u orphans 0 dangling 0`, first failure in full |
| 6 | Pools hold no outside heap or COM pointers | In the lab, scan each saved live slot for dwords outside the image, the pools, the manager and the asset heap ranges, and log the first 16 distinct offsets per pool | an empty list, or a list to check by hand |
| 7 | Determinism of the effect state | Hash the pools' live bytes at frame N in the depth-0 run and the depth-7 run (seed restored) | equal hashes on every 10th frame |
| 8 | Visual | Two copies under Proton, delay 0 with 90 ms netem (depth about 6), Ryu mirror fireballs; record the window and step through the frames around a hit, then compare with a local Versus | full spark animation, trail continues after a mispredicted hit |

Order: 1 and 2 first (they decide between (b) and (c)), then 3 as the baseline of the bug, then 5, 6, 7 with (b)
behind its switch, then 3 and 4 again, then 8.

### 5.5 Other unknowns

- A free pool slot is never read before the alloc that reuses it is initialised (`EmEffectEcb_ctor` initialises
  most fields; whether every node and element type initialises all the bytes it reads is **not verified**).
  Experiment 7 would catch a dependence on stale bytes as a hash difference.
- The assets an Ecb points at stay loaded for the whole fight (**inference**).
- Whether `Vfx::Impl::Actor::vf11` always reaches `ParticleVisualComponent::vf17` (3.1 step 7 and 4.3 rely on it).
- Whether hit sparks are particle visuals with a duration in the resource (+0x34) or object visuals; experiment 3
  shows it.
- `VfxDelete` (S 0x5304B0) behaviour (4.3).

## 6. Implementation outline (Q6)

### 6.1 Modules

- **`src/game/EffectState.{hxx,cxx}`** (about 280 lines). Owned by the battle session object that owns the rings
  today; no globals.
  - `struct EvaPoolView { BYTE* heap; BYTE* elements; void** freeStack; DWORD capacity, used, peak; };`
    `static_assert(sizeof(EvaPoolView) == 0x18)`; `struct EvaManagerView` with the offsets of section 1.1.
  - `class EffectState { public: static std::optional<EffectState> Open(const EffectBuild&); void Save(DWORD frame);
    RestoreResult Restore(DWORD frame); };` `Open` validates the build (vftable, counts {256, 1024, 2048}, each pool's
    `freeStack == elements + capacity * size` with sizes 0xF0, 0x50, 0x120) and preallocates the 16 slots; a failed
    check returns nothing and logs why (the battle then runs with the game's own tick, which is visible as fast
    effects, not hidden).
  - `RestoreResult` is an enum (`Restored`, `NotInRing`, `ContainerMissed`, `DecorFxChanged`), logged by the caller.
  - The lock guard takes the three critical sections in order.
- **`src/game/VfxReclaim.{hxx,cxx}`** (about 120 lines): the deferral of 4.3, its death-frame map (cleared per
  battle), the orphan audit and sweep.
- **`src/game/PresentationActors.{hxx,cxx}`** (about 60 lines): the live-frames-only policy for
  `Decor::Detail::Actor`, replacing `PatchDecorResim` and `ActorUpdateHook` (about 35 lines removed).
- **`Sidecar.cxx`**: delete `PatchEffectTick` / `EffectTickHook` and their call (about 35 lines); call
  `EffectState::Save` in `GgpoSave` beside `RecordExtra`, and `Restore` in `RestoreFrame` after `RestoreExtra`. The
  lab's `StressCheck` and lab frame paths restore through the same `RestoreFrame` rather than their own copy of the
  sequence, so the lab tests what netplay runs.
- **Tests**: `tests/game/effect_state_test.cxx` (about 180 lines) on synthetic pools: live-set computation from the
  free stack, save and restore round trip, refusal paths, lock order.

Total: about 650 lines added, 70 removed. No file crosses 1,000 lines (`Sidecar.cxx` shrinks).

### 6.2 Build-table fields

An `EffectBuild` table in `EffectState.cxx`, keyed like `OnlineBuild` (by build name), so the 60-column positional
`Build` does not grow:

| Field | S | C | Match |
|---|---|---|---|
| `evaManager` (object) | 0x11D0158 | 0x11C9F58 | imm (ctor `mov [..], vftable`); also `globalRngSeeds[1]` - 4 - 0x9C (table) |
| `evaManagerVftable` | 0xE4CA24 | 0xE47884 | imm |
| `ecbVftable` (audit) | 0xE4D744 | 0xE485B4 | imm (`EmEffectEcb_ctor`) |
| `vfxContainerVftable` | 0xE3A3EC | 0xE353BC | table (`MementoTable`) |
| `vfxContainerReclaimSlot` (slot 14) | 0xE3A424 -> 0x87B720 | 0xE353F4 -> 0x876550 | slot; function sig 128 |
| `vfxActorVftable` | 0xE39F34 | 0xE34F04 | table |
| `vfxActorAliveSlot` (slot 15) | 0xE39F70 -> 0x49BE40 | 0xE34F40 -> 0x49C650 | slot; function cmp 1.00/1.00 |
| `decorFxFactory`, `decorFxDeleter` | 0xB562D0, 0xB55C70 | 0xB51720, 0xB510C0 | sig 64 (C 0xB51720 also named in `System.cxx`); cmp 1.00/1.00 |
| `decorActorVftable` | from RTTI (`.?AVActor@Detail@Decor@Battle@SFTK@XG@@`) | same | to be generated by `tools/memento_table.py`'s RTTI walk |

### 6.3 Order of work

1. Lab experiments 1 and 2 (logging only, behind `SFXT_LAB`). They decide (b) or the stopgap (c).
2. Experiment 3 on today's build: the baseline of the bug, kept as the regression line.
3. `EffectState` with its validation and audit, behind a switch, with `SFXT_EFFECT_RESIM=1` set so the game ticks in
   the resim; run experiments 5, 6, 7.
4. `VfxReclaim`; run experiment 5 at depth 7 for 10 minutes of fireball bots (orphans 0, peaks bounded).
5. `PresentationActors` replacing `PatchDecorResim`; experiment 4.
6. Delete `PatchEffectTick`, `EffectTickHook`, `PatchDecorResim`, `ActorUpdateHook` and both environment switches
   once 3 to 5 are green; one build for all of it.
7. Two-copy Proton run (experiment 8), thermo-nuclear review, then a Nightly candidate.

## 7. Address table

| What | S | C | Match |
|---|---|---|---|
| `EmEffect` manager object | 0x11D0158 | 0x11C9F58 | imm |
| `EmEffect_GlobalCtor` | 0x780AD0 | 0x780580 | cmp 0.96/1.00 (named in `System.cxx`) |
| `EmEffect_GetInstance` | 0x780BD0 | 0x780680 | cmp 1.00/1.00 |
| `EmEffect::vf2` init pools | 0x780980 | 0x780430 | sig 16 |
| `EmEffect::vf5` create effect | 0x780C00 | 0x7806B0 | sig 64 |
| `EmEffect::vf6` destroy effect | 0x780750 | 0x780200 | sig 64 |
| `EmEffect::vf8` stop emission | 0x780730 | 0x7801E0 | sig 64 |
| `EmEffect::vf10` tick | 0x7808E0 | 0x780390 | sig 16 |
| `EmEffect::vf12` draw | 0x780D80 | 0x780830 | sig 16 |
| `EmEffectEcb_Tick` (`EffectTickHook` target) | 0x767930 | 0x7673E0 | sig 24, cmp 1.00/1.00 |
| `EmEffectEcb_ctor` | 0x7672B0 | 0x766D60 | cmp 1.00/0.99 |
| `EmEffectEcb_InitFromResource` | 0x767C10 | 0x7676C0 | cmp 1.00/1.00 |
| `EmEffectEcb_ReleaseNodes` | 0x766D40 | 0x7667F0 | sig 48 |
| `EmEffectEcb_Draw` | 0x767DE0 | 0x767890 | cmp 1.00/1.00 |
| `EmEffectEcb::vf1` (no nodes) / `vf14` (set step) | 0x766C00 / 0x766B90 | 0x7666B0 / 0x766640 | sig 24 / sig 16 |
| `EmEffectRuntime_IsFinished` | 0x765EF0 | 0x7659A0 | sig 16 |
| `EmEffectPools_CreateNode` | 0x7669E0 | 0x766490 | sig 16 |
| `EvaApp::vf9` (pool counts) | 0xAF5C50 | 0xAF1590 | sig 96 |
| EmTraceEngine object / ctor | 0x11CFFA0 / 0x77E8A0 | 0x11C9DA0 / 0x77E350 | imm / cmp 1.00/0.98 |
| `ParticleVisualComponent::vf4` draw | 0x870290 | 0x86B0C0 | sig 64 |
| `ParticleVisualComponent::vf5` spawn | 0x86FC50 | 0x86AA80 | sig 64 |
| `ParticleVisualComponent::vf9` age | 0x86FFC0 | 0x86ADF0 | sig 64 |
| `ParticleVisualComponent::vf15` tick | 0x86FB30 | 0x86A960 | sig 24 |
| `ParticleVisualComponent::vf16` stop | 0x86FAE0 | 0x86A910 | cmp 0.94/1.00 (sig ambiguous) |
| `ParticleVisualComponent::vf17` release | 0x86FA10 | 0x86A840 | sig 96 |
| `Vfx::VisualComponent` memento record / restore | 0x49EDE0 / 0x49EE10 | 0x49F360 / 0x49F390 | sig 16 / sig 24 |
| `TraceVisualComponent::vf25` (seek restore) | 0x86E630 | 0x869460 | sig 16 |
| `Vfx::Impl::Container` ctor | 0x87D7E0 | 0x878610 | cmp 1.00/1.00 |
| `Container::vf6` record / `vf7` restore | 0x87CC40 / 0x87BAE0 | 0x877A70 / 0x876910 | sig 64 / sig 128 |
| `Container` memento size / record / restore | 0x87B6A0 / 0x87B640 / 0x87B600 | 0x8764D0 / 0x876470 / 0x876430 | sig 16 / 24 / 24 |
| `Container::vf11` spawn / `vf14` reclaim | 0x87C960 / 0x87B720 | 0x877790 / 0x876550 | sig 48 / sig 128 |
| `Vfx::Impl::Actor::vf6` record / `vf7` restore | 0x87E9D0 / 0x87DB90 | 0x879800 / 0x8789C0 | sig 64 / sig 24 |
| `Vfx::Impl::Actor` memento record / restore | 0x87DD20 / 0x87DBD0 | 0x878B50 / 0x878A00 | sig 64 / sig 96 |
| `Vfx::Impl::Actor::vf13` spawn id / `vf15` alive | 0x49BE20 / 0x49BE40 | 0x49C630 / 0x49C650 | sig 24 / cmp 1.00/1.00 |
| `DecorFx::ParticleComponent::vf3` (tick) | 0xB11B90 | 0xB0CFC0 | cmp 1.00/1.00 |
| DecorFx stop helper | 0xB11B40 | 0xB0CF70 | cmp 1.00/1.00 |
| `DecorFx::VisualComponent::vf4` (draw) | 0xBA9390 | 0xBA4770 | sig 48 |
| `DecorFx::Detail::Actor::vf13` | 0x85F570 | 0x85A390 | cmp 1.00/1.00 (sig ambiguous; C 0x85A2A0 rejected at 1.00/0.50) |
| DecorFx factory / effect deleter | 0xB562D0 / 0xB55C70 | 0xB51720 / 0xB510C0 | sig 64 / cmp 1.00/1.00 |
| `Decor::ReactionComponent::vf3` | 0x890090 | not ported | (reading only) |

## 8. Resolved after the first pass

Second static pass, 2026-12-03, same Steam database, same lock rule (taken, opened without auto-analysis, closed with
save, deleted; twice). Names added: `Lua_Effect_Create` (0xB562D0), `Lua_RegisterEffectModule` (0xB56BA0),
`Field_RegisterLuaModules` (0x8984A0), `VfxContainer_DeleteTask` (0x5304B0), `VfxActor_KillBody` (0x876720),
`DecorFx_EcbDeleter` (0xB55C70), `Afx_RenderThreadLoop` (0x57AC50), `Afx_RenderThreadFrame` (0x56CFD0),
`Afx_MainThreadFrame` (0x56CD20), `InputDirector_RollbackRequest` (0x82A440), `EmEffectNode_SimpleSprite_ctor`
(0x595400); comments at 0x87BB64, 0xB63B40, 0xB5F9E0, 0x830EE0, 0x56CD20. Confidence is given per answer: **high**
(read in the code end to end), **medium** (read, one step inferred), **low** (inference; the lab decides).

### 8.a Threads: who creates, ticks, draws and destroys Eva effects

**The frame.** The app object's main-thread frame `Afx_MainThreadFrame` (S 0x56CD20) pumps messages, sets the render
thread's "go" event (app +0x18), runs the update (`sub_57B2E0` -> `EvaApp::vf2` S 0xAF5B70 -> `GameApp::vf2` -> the
current phase's slot 5), and then waits for the render thread's "done" event (+0x1C). `EvaApp::vf2`, after the phase
update, hands the Eva draw context's command block (S 0x13359E0 = context 0x1334FB0 + 0xA30) to the graphics engine.
The render thread exists only when `$Afx/RenderingThread` is 1 (`sub_57C920` creates "Afx Rendering" running
`Afx_RenderThreadLoop`, which calls app slot 7 = `Afx_RenderThreadFrame` S 0x56CFD0): it waits for "go", runs
`sub_57B720` (the graphics engine executes the submitted command lists: GE +0x20 object slots 4 and 5, then GE slot 6)
and the phase's slot 6, sets "done". In a battle the phase is `App::GamePhase` (vftable S 0xE0F5E0 / C 0xE0A5C0): slot
5 (S 0x403720 / C 0x4037E0) is the whole game update, slot 6 is the shared no-op (S 0x449850 / C 0x478330). **So the
render thread runs no game code during a fight: it executes command lists only** (high).

**Every creator.** The 30 references to the manager (section 1.2) plus `EmEffect_GetInstance`'s single caller give
exactly two code paths to `EmEffect::vf5`, the only drawer of the manager seed:

| Path | Reached from | Thread |
|---|---|---|
| `ParticleVisualComponent::vf5` | `Container::vf11` spawn (under the container's +0x898 lock), battle update | game (main) |
| `Lua_Effect_Create` (S 0xB562D0 / C 0xB51720), the Lua function `Effect.Create` | Lua states made by `Field::ActorFactory::vf1` (S 0xB187A0 / C 0xB13BD0, stage build, via S 0xBD5290 -> 0xBD4F90) and by `Field::Detail::Actor::vf25` (S 0x89E700 / C 0x899520: make a Lua state with `Field_RegisterLuaModules`, run a script file and a string, close it) | game (main), see 8.c |

Ticks (`ParticleVisualComponent::vf15`, `DecorFx::ParticleComponent::vf3`), stops and destroys (8.d) are all reached
from the battle update's task maps; draws from the battle draw (8.b). All on the main thread (high).

**The three critical sections.** +0xD8 guards the effect pool and the live list (`EmEffect::vf5` takes it around pop,
`EmEffectEcb_ctor`, `InitFromResource` and the sorted insert; `vf6` around unlink and free); +0x6C guards the node pool
(`EmEffectPools_CreateNode` S 0x7669E0 takes allocator +8 = manager +0x6C; the tick frees finished nodes under it);
+0x84 the element pool. Nested order on every path: +0xD8, then +0x6C, then +0x84 (high).

**Other threads that exist** (every `_beginthreadex` caller): "Afx Rendering", "AE Stream" (XAudio, S 0x57F510), CRI
audio (S 0x5CA830..0x5CAAB0), the pad thread (S 0x7A51F0), "Resource Manager" (`ResourceProcessor`, S 0x7A01A0: a job
queue whose jobs run `job->vf0()` and `vf1()` on that thread), "GameBootPhase" (boot only), and two Eva thread objects
(S 0x7C4F90). None of them reaches `EmEffect` through a direct call. The off-thread seed draw of the BETA13 lab run is
**not explained statically**: the only way left is a Resource Manager job that ends in a Vfx spawn or a Lua
`Effect.Create`, which no static path shows (low). Experiment 1 stays the gate.

**Is a pool restore safe?** It runs inside the battle update on the main thread (GGPO's load is called from there), the
same thread that ticks, spawns, reclaims and records draws, so it never interleaves with them.
(i) Render thread off ("Faster display", the default): safe; nothing else touches the pools. (ii) Render thread on:
equally safe for the pools, because the render thread reads only command lists (8.b). In both cases hold the three Eva
critical sections, in the order above, around `Save` and `Restore` (`src/game/EvaLocks.hxx`): free when uncontended,
and it excludes the one unexplained creator if it exists. No thread needs to be quiesced (medium: high for the render
thread, low for the unexplained creator).

### 8.b Draw recording

`System::vf4` (S 0x830EE0 / C 0x82BCF0) is the battle draw; it calls the render manager (System +0x34) with the draw
mask unless control word [12] is set (8.h). `ParticleVisualComponent::vf4` (S 0x870290) and `DecorFx::VisualComponent::vf4`
call `EmEffect::vf12` -> `EmEffectEcb_Draw` (S 0x767DE0), which walks the Ecb's nodes and calls each node's draw: the
particle draws (`EmEffectSpriteParticle::vf17` S 0x75D3B0 and siblings) **copy** positions, UVs and colours out of the
elements into vertex records, and the emitters write values into the context's command buffer (+0xA30 cursor). No
command holds a pointer into a pool. The context is the single global 0x1334FB0 and its block is submitted by
`EvaApp::vf2` after the phase update, so recording happens on the main thread, inside the frame, after the update.
A restore runs before the draw of the same frame on the same thread: no frame can tear (high).

### 8.c DecorFx: when stage effects are made, and which actors tick

`Effect.Create` is a Lua binding (module "Effect": Create, Release, ReleaseGroup, Kill, KillGroup, Search, SetTranslate,
SetRotate, Hold, SetResetType, SetGroup, SetMoveAll; `Lua_RegisterEffectModule` S 0xB56BA0 / C 0xB51FF0). The module is
put only into Lua states built by `Field_RegisterLuaModules` (S 0x8984A0 / C 0x8932C0), whose two callers are the stage
build (`Field::ActorFactory::vf1`, load time) and `Field::Detail::Actor::vf25` (a one-shot script runner, vftable slot 25
at S 0xE37828). The callers of slot 25 are virtual and were not resolved. So: stage effects are made at stage load
(high), and **a stage script run during a fight could make or release one** (not excluded, low). Release frees the Ecb
through `DecorFx_EcbDeleter` (S 0xB55C70 / C 0xB510C0 = `EmEffect::vf6`) when the DecorFx actor's shared pointer dies;
Kill only stops emission (DecorFx actor slot 13 -> S 0xB11B40). The design's guard stands: hook `Lua_Effect_Create` and
`DecorFx_EcbDeleter`; a call during a fight frame calls `EffectState::DisableForBattle()` (one log line).

Actor classes sharing the update `XG::SFTK::Actor::vf1` (S 0x4779C0 / C 0x478150), the decor test's two matches:
`Decor::Detail::Actor` (vftable S 0xE38C64 / C 0xE33C34) is presentation, runs on live frames only;
`DecorFx::Detail::Actor` (S 0xE3BCBC / C 0xE36C8C) holds pool state and **must tick in a resim**. `Field::Detail::Actor`
does not match the old test and is not touched. `src/game/PresentationActors` classifies by these vftables (high for
the identities; medium that decor models write nothing gameplay reads, as in 4.5).

### 8.d Every path that frees a Vfx object or an Eva effect

| Path | What it frees | Deferral |
|---|---|---|
| `Container::vf14` reclaim (S 0x87B720 / C 0x876550), run every frame as the task **"VfxDelete"**: `VfxContainer_DeleteTask` (S 0x5304B0 / C 0x5306B0) is `this->vf14()`, registered by `Container::vf3` (S 0x87D030 / C 0x877E60) at order 0x04A00001. So "VfxDelete" is not a message handler: it is the reclaim | dead objects: `vf11(0)` kill, unlink, slot back; also prunes the 48-byte group records (+0x8B0) by the same getter | **deferred** (VfxReclaim) |
| `Vfx::Impl::Actor::vf11` kill (S 0x87E7C0 / C 0x8795F0) -> `VfxActor_KillBody` (S 0x876720 / C 0x871550) | resets the actor and calls the visual component's slot 17 (`ParticleVisualComponent::vf17`, `EmEffect::vf6`) **confirmed** | the callee of every row |
| `Container::vf7` restore (S 0x87BAE0 / C 0x876910) | objects born after the restored id (8.i), `vf11(1)` | intended: they did not exist |
| `Container::vf23(1)` (S 0x87C5A0 / C 0x8773D0) kill all; `vf23(0)` stops the pending vector under +0x898 | every listed object | battle end: `VfxReclaim::Clear()` |
| `Container::vf5` reset (S 0x87C3D0 / C 0x877200) | every slot object's slot 5, lists and slot stack reset | round reset: `Clear()` |
| `Container::vf13` (S 0x87C880 / C 0x8776B0) | stops objects flagged at +0xB8 (`sub_876A60(1)`) | not a free |
| `ParticleVisualComponent::vf5` respawn | the slot's previous Ecb before creating the new one | inside spawn: born-after rule |
| `DecorFx_EcbDeleter` | a stage effect, when its DecorFx actor dies (Lua Release/ReleaseGroup S 0xB55E10 / 0xB55D60, field teardown) | guard of 8.c |
| `EmEffectEcb_Tick` | finished nodes and dead particles (pool memory only) | part of the snapshot |
| `EvaApp::vf10` | the pools, at exit | n/a |

`Container::vf7` does not use the alive getter (it compares spawn ids), the update tasks VfxPre0/Post0/Pre1/Post1
(`Container` slots 15, 18, 16, 19; S 0x87CC10 / 0x87D3B0 / 0x87CBE0 / 0x87D380, C 0x877A40 / 0x8781E0 / 0x877A10 /
0x8781B0) read the alive word themselves, so a deferred dead object is neither updated nor ticked (high).

### 8.e Re-initialisation of a reused entry

- **Nodes:** each concrete node's construct (`EmEffectNode_SimpleSprite_ctor` S 0x595400 / C 0x5951E0, reached from the
  pool pop in S 0x595190 and its eight siblings) writes every dword of the 0x50 bytes (high for the one read, medium for
  the eight siblings of the same shape).
- **Effects:** `EmEffectEcb_ctor` writes +0x00..+0x1C, the matrix +0x30..+0x70, +0x70..+0x9C, +0xD0..+0xE4 and the
  vectors its `sub_44C120` calls return into; `InitFromResource` then writes the resource, seed and node list. Only
  padding is left (medium).
- **Elements:** written field by field by the emitter's init (`EmEffectOmniEmitter::vf14` S 0x75F360 writes +0x0C, +0x10,
  +0x14, +0x30..+0x40, +0x80..+0x88 of its state block, and the particles' emit paths their own fields). Not every byte.

So "save only live slots" restores every byte any live entry has, and a reused element can hold bytes of an earlier
owner in fields its new owner has not written yet. Those bytes are the same in a first run and its resim only if the
free slot's bytes are; they are not restored. Whether any element field is read before it is written is **not
verified** (low risk: the visible fields are written at init). Zeroing dead slots would not help: the first run read
the stale bytes, not zeros. The rule: live-only, dead slots left as they are; experiment 7 (hashes of the live bytes
at depth 0 and depth 7) catches a dependence, and the fix if it shows is a full copy of the element pool only.

### 8.f What in an entry is not plain data, and the rule

Read in `EmEffect::vf5`, `EmEffectEcb_ctor`, `InitFromResource`, `EmEffectPools_CreateNode`, the node constructs and the
sprite draw: an entry holds vftables, pool addresses (list and child links, the node's element, the Ecb's `EmRandom`
pointer), manager addresses (the list sentinel, the allocator +0x64), and raw pointers into effect resource data (Ecb
+0x14 the resource, +0x18 resource+0x10; node +0x20 the resource node). **No reference count is taken anywhere on those
paths (no interlocked operation), no COM pointer, no sound handle, no task or callback registration.** Textures are
reached at draw time through the global texture manager by index. The only reference-counted object near an Ecb is
`ParticleVisualComponent`'s `shared_ptr` at +0x10C, whose deleter is the no-op S 0x449850: it owns nothing.

The resources an Ecb points at are owned by the Vfx objects' resource tables (`ParticleVisualComponent` +0xF4, a
vector of `shared_ptr`s, set at spawn) and by the stage, and are released only when those objects are torn down at
battle end, not within a fight (medium).

**The rule:** Save and Restore copy bytes and run no game code: no constructor, destructor, allocator or deleter.
Both directions balance by construction. An effect created after the saved frame owns nothing outside the pools, so
writing the free stack and counts back is its whole release; its owner (a Vfx object born after the frame) was killed
by `Container::vf7` before the pool restore, and its other owner kind (DecorFx) cannot appear mid-fight without
tripping the guard. An effect destroyed after the frame comes back with pointers into resources that are still loaded,
because no resource is released inside a fight, and its owner object is still in its container because VfxReclaim held
it. What must hold for this: the order (container restore first, then pools), the deferral, and the DecorFx guard.

### 8.g Community addresses

Matched with `port_by_signature.py` (sig N) or `compare_at.py` at the neighbours' delta (cmp a/b), vftables by the
slot functions' pointers in `.rdata` (slot).

| What | S | C | Match |
|---|---|---|---|
| `Lua_Effect_Create` / `Lua_RegisterEffectModule` | 0xB562D0 / 0xB56BA0 | 0xB51720 / 0xB51FF0 | sig 64 / cmp 1.00/1.00 |
| Lua Kill / Release / ReleaseGroup / KillGroup | 0xB55770 / 0xB55E10 / 0xB55D60 / 0xB55CB0 | 0xB50BC0 / 0xB51260 / 0xB511B0 / 0xB51100 | cmp / sig 32 / cmp / cmp, all 1.00/1.00 |
| `Field_RegisterLuaModules` / `Field::Detail::Actor::vf25` | 0x8984A0 / 0x89E700 | 0x8932C0 / 0x899520 | sig 24 / sig 64 |
| `Field::ActorFactory::vf1` | 0xB187A0 | 0xB13BD0 | cmp 1.00/1.00 |
| `Container::vf3` / `vf5` / `vf7` / `vf13` / `vf23` | 0x87D030 / 0x87C3D0 / 0x87BAE0 / 0x87C880 / 0x87C5A0 | 0x877E60 / 0x877200 / 0x876910 / 0x8776B0 / 0x8773D0 | sig 64 / 48 / 128 / 48 / 64 |
| `Container` slots 15, 16, 18, 19 | 0x87CC10 / 0x87CBE0 / 0x87D3B0 / 0x87D380 | 0x877A40 / 0x877A10 / 0x8781E0 / 0x8781B0 | sig 24 |
| `VfxContainer_DeleteTask` | 0x5304B0 | 0x5306B0 | sig 16 |
| `Vfx::Impl::Actor::vf11` / `VfxActor_KillBody` | 0x87E7C0 / 0x876720 | 0x8795F0 / 0x871550 | sig 64 |
| `XG::SFTK::Actor::vf1` (shared actor update) | 0x4779C0 | 0x478150 | sig 16; slot 1 of both decor vftables |
| `Decor::Detail::Actor` vftable | 0xE38C64 | 0xE33C34 | slot 3 (S 0x891090 -> C 0x88BEB0, sig 96) |
| `DecorFx::Detail::Actor` vftable | 0xE3BCBC | 0xE36C8C | slot 3 (S 0x85F770 -> C 0x85A590, sig 96) |
| `App::GamePhase` vftable / slot 5 | 0xE0F5E0 / 0x403720 | 0xE0A5C0 / 0x4037E0 | slot / cmp 1.00/1.00 |
| `Afx_MainThreadFrame` / `Afx_RenderThreadFrame` / `Afx_RenderThreadLoop` | 0x56CD20 / 0x56CFD0 / 0x57AC50 | 0x56C870 / 0x56CB20 / 0x57A980 | cmp 0.95/1.00 / sig 16 / sig 16 |
| Render thread creation (`sub_57C920`) / `EvaApp::vf2` | 0x57C920 / 0xAF5B70 | 0x57C680 / 0xAF14B0 | sig 16 / sig 48 |
| `System::vf4` (battle draw) / `System::Update` | 0x830EE0 / 0x831140 | 0x82BCF0 / 0x82BF50 | sig 16 (Update matches BATTLE_INPUT) |
| `DirectorMediator` slots 27, 28, 30, 31, 32 | 0xB616E0 / 0xB5FBC0 / 0xB5FA60 / 0xB5F9E0 / 0xB5F8F0 | 0xB5CAC0 / 0xB5AFA0 / 0xB5AE40 / 0xB5ADC0 / 0xB5ACD0 | sig 64 / 32 / 32 / 16 / 256 |
| `InputDirector_RollbackRequest` | 0x82A440 | 0x825250 | cmp 1.00/1.00 (as BATTLE_INPUT) |
| `ActorMediator` slot 19 (the spawn clock, 8.i) | 0xB63B40 | 0xB5EF20 | cmp 1.00/1.00 at the `DirectorMediator` delta (two siblings also score 1.00: confirm by the "Input" immediate) |
| `EmEffectNode_SimpleSprite_ctor` | 0x595400 | 0x5951E0 | sig 512 |

### 8.h The game's native replay, and whether it masks presentation

The online input director's pre-update check `InputDirector_RollbackRequest` (S 0x82A440 / C 0x825250) passes a pending
request to the battle's `DirectorMediator` (the object every director reaches through its weak pointer at +0x4C;
vftable S 0xE3EBAC) slot 31 (S 0xB5F9E0 / C 0xB5ADC0) with `{lo = key, hi = from}` and `count`, then sets D+0x58 =
from + 1. Slot 31:

1. calls slot 27 (S 0xB616E0 / C 0xB5CAC0) = **restore every director** (S 0xB61AF0: each director's slot 7 with the id)
   **and every object of the actor map** (S 0x833660: each object's slot 7), i.e. the engine's own `RestoreAll`;
2. writes the System control struct (System +0x54, reached through mediator +0x3C): [9] = count, [11] = 1.

The next `System::Update` (S 0x831140) then runs `count` substeps in one call. A substep is the same work as a live
frame: the second task map's slot 9, the first map's slot 8, the jobs (System +0x2C), the second map's slot 10 (the Vfx
tasks VfxDelete/VfxPre/VfxPost, the Eva tick, the decor and DecorFx updates, fighters, projectiles, sound actors all
live in these maps). The once-per-update tail (first map's slot 9, jobs' slot 1) runs once after the substeps unless
control [10] is set. Afterwards [8..11] are reset to 1, 1, 0, 0. Slot 30 (S 0xB5FA60) is the same speed-up without the
restore (catch-up when 30 frames behind, `count = 2`); slot 28 (S 0xB5FBC0) sets [8] = n, [10] = [12] = 1: n frames
per update **with the battle draw skipped** (`System::vf4` returns while [12]), used for the replay channel's
fast-forward; slot 32 (S 0xB5F8F0) reads [11].

**Readers of a "replaying" state:** [11] is read by `System::Update`'s gate and slot 32; [12] by `System::vf4` only.
A scan of every `+0x80` slot load in the battle, Vfx (S 0x86E000..0x87FFFF), Eva (0x750000..0x790000), Decor, DecorFx
and Battle::Sound code finds no caller of slot 32 there; none of the effect functions decompiled for this document
(spawn, age, tick, stop, release, reclaim, the Vfx tasks, the DecorFx tick, the Eva tick) reads the control struct.
**The native rollback masks nothing per subsystem: it restores the mementos and re-runs every substep blindly**;
effects, decor and sounds re-run (the Eva state of effects born before the target is re-ticked, as section 2.3 found),
and only the draw happens once per displayed frame because it is outside the substep loop. The Battle::Sound actor's
restore (S 0x8812D0) is the one presentation-aware piece: it stops real sounds started after the id's high word, for
the replay to start them again (the sidecar's comment in `System.cxx`). That matches Capcom's 2012 sound complaints.
Consequence: there is no native flag to borrow; the pool restore is needed whichever loop drives the resim, and
`PresentationActors` must key on our own "this update re-simulates" state, which the core owns (high for the control
struct and slot 31, medium for "no reader": a scan, not a proof).

### 8.i The memento id's high word and the spawn clock (the rollback core's R13 / X1)

- `Container::vf7` keeps an object iff `spawnId <= (int)id.hi`, a **signed** compare (`cmp eax,[ecx+4]; jle`, S 0x87BB64):
  the **high** word, as the core says (high).
- The spawn id is set once at spawn: `Container::vf11` calls the actor mediator's slot 19 (the container's weak pointer
  at +0x4C is an `ActorMediator`) and passes it to the object's slot 12. `ActorMediator::vf19` (S 0xB63B40 / C 0xB5EF20)
  finds the director named "Input" and returns `Input::Detail::Director` **+0x58, the current input frame**, or -1 when
  there is none (high).
- That clock is 0 after every RoundStart (BATTLE_INPUT §3/§6), incremented by the input director's slot 10 **once per
  substep** of `System::Update`, after the actors' updates of that substep **and after the pre job list** (VfxDelete,
  VfxPre). The post job list (VfxPost) and the actors' slot 9 run **after** the increment, in the same update: their
  spawns carry the next frame's stamp (corrected by the state-graft engineer, EMBER_ROLLBACK_CORE.md 2.2 "As built";
  the first version of this bullet said only "after the actors' updates"). A substep runs only when no pause bit is set
  (System +0x54 [5] without [6]): the stall bit 0x10, the offline pause and the KO freeze stop it (high). Hitstop is per
  fighter and does not stop the substep loop, so the clock runs through it (medium); super freeze was not traced (low,
  X1). It is per round, not per battle and not per container. **It is not in the input director's memento**: that
  memento is the rings at +0xB4 on (Input::Detail::Director slots 3/4 copy +0xB4, 0x20020 B). The clock lives in the
  input window extra (E1, Input::Detail::Director +0x10..+0x100, `BattleExtras`), which every load writes back, so a
  restore rewinds it all the same (high: corrected by the state-graft engineer; the first version of this bullet placed
  it in the memento).
- **The sidecar's `{frame, 0}`** therefore keeps only objects with spawn id <= 0: every Vfx object spawned after the
  round's first input frame is killed by every restore and never re-spawned unless its spawn falls inside the replayed
  span. Hit sparks that survive one frame and every fireball trail disappear at the first rollback after their spawn.
  **This alone produces "hit effects end right away" and "fireballs lose their trail"**, independently of the Eva tick
  (high for the mechanism, the lab confirms the size of it).
- **Which high word is right.** An object spawned in the update after save S carries the clock value that S already
  holds (the increment comes near the end of a substep; VfxPost and the actors' slot 9 come after it and so err the
  other way: a restore to their own frame kills them, an effect lost, never a dangling one). With `hi = clock at the save`, that object survives a restore to
  S: an off-by-one. The native request uses `hi = from` and leaves the clock at `from + 1`, i.e. **hi = clock - 1**. So
  the key should be `{GGPO frame, clock read after the update - 1}` (signed; -1 at a round's first frame kills
  everything, which is right). With a stopped clock (a paused update that still spawns, e.g. from the flow scene),
  born-after cannot be told from the clock at all; whether anything spawns while paused is X1's to measure.

**Where this document and EMBER_ROLLBACK_CORE.md (d99426d3) disagree:**

1. Frame key: the core takes `hi = slot19()` read right after the frame's update; 8.i says `slot19() - 1` (native rule).
2. Effects interface: the core (5.2) quotes this document's first-pass outline: `std::optional<EffectState>
   Open(const EffectBuild&)`, `void Save(DWORD)`, `VfxReclaim::AfterRestore()`. The module as built is
   `std::variant<EffectState, OpenError> Open(GameMemory, const EffectBuild&)` (one per-build table, `EffectBuild.hxx`,
   shared with `PresentationActors`), `SaveResult Save(frame)`, `RestoreResult Restore(frame)`,
   `VfxReclaim::BeginUpdate(frame)` before each update and `VfxReclaim::Restored(frame)` after a restore (the frame is
   needed: deaths noted at or after it are forgotten), `EffectState::DisableForBattle()` for the DecorFx guard. Section
   9 is written against the module.
3. The core files the modules under `game/battle/`; this branch has them in `src/game/` (PORT_DESIGN's layout). Moving
   them is one rename when the core lands.

The order agrees: effects save is the last step of Save, effects restore the last step of Load, after every object
memento and the gap regions; both key by the GGPO frame.

## 9. Wiring plan

**As built (package C5, 2026-12-03).** The plan below is carried out in the rollback core, not the sidecar: the modules
are in `src/game/battle/` inside `sfxt_game`, `EffectBuild` is resolved from `BattleAddresses.inc`, and
`game::BattleEffects` owns the pools, the reclaim and the five hooks of 9.4; `battle::GameBattle` calls its `Save` last in
a save and its `Restore` last in a load (EMBER_ROLLBACK_CORE.md 5.3, "As built (B4/C5)"). The sidecar call sites of 9.3
are not wired. The in-game experiments are listed in order in `docs/design/EMBER_ROLLBACK_INGAME.md`.

The modules are in `src/game/` (`EffectState`, `EvaLocks.hxx`, `VfxReclaim`, `PresentationActors`) with their tests in
`tests/game/` (`SfxtEffectState`), built as the static library `sfxt_game_effects` (`cmake/sfxt_35_game_effects.cmake`).
Nothing calls them yet. This section is written against `src/sfxt/Sidecar.cxx` at
f0683502 (the parked sidecar) so the follow-up is mechanical; if the rollback core (EMBER_ROLLBACK_CORE.md 2.3 and 4.8)
lands first, the same calls go into `GameBattle::Save` step 6 and `GameBattle::Load` step 7, in the same order.

### 9.1 Precondition: the memento key (8.i)

The pool restore is only as right as `Container::vf7`'s born-after kill. Today's `{frame, 0}` over-kills (every Vfx
object spawned after the round's first frame dies at every restore): safe for the pools (their Ecbs are released by
the game before the pools are written) but it throws the effects away, so the visible fix needs the key's high word to
be the spawn clock. The high word must be **`ActorMediator` slot 19 read after the frame's update, minus 1** (8.i). A
high word one too large keeps an object born after the frame, whose Ecb the pool restore then frees under it: a
dangling pointer, not a cosmetic error. So: ship the pool restore only together with the key fix, and keep experiment
5's dangling check (9.5) on in the lab until X1 has measured the clock through hitstop, KO freeze and supers.

### 9.2 Ownership and battle life

One `EffectsRollback` value owned by the sidecar's battle state (PORT_DESIGN "BattleState"; in the parked sidecar a
`std::optional` next to `g_extraState`):

```cpp
struct EffectsRollback {
	game::EffectBuild build;                  // kSteamEffectBuild or kCommunityEffectBuild, .Rebased(imageDelta)
	std::optional<game::EffectState> pools;   // Open once per process (the pools live for the process)
	game::VfxReclaim reclaim;
};
```

- At DLL attach, after the build is known: `BindVfxReclaimHooks(reclaim, originalReclaim, originalAlive)` and
  `BindPresentationHooks(build, originalActorUpdate)`, then install the hooks (9.4).
- In `Update` when a new System is seen (the place that resets `g_extraState`): `Open` if not yet open
  (`GameMemory{}`, `build`; a failure logs
  `effects: open failed (%s): the battle runs with the game's own effect tick` and leaves `pools` empty), else
  `pools->Reset()`; `reclaim.Clear()`.
- At a round reset (where the sidecar logs "ring reset" and refuses rollbacks; `Container::vf5` runs there):
  `reclaim.Clear()`. Held objects are reclaimed by the next frame's VfxDelete as usual.

### 9.3 Call sites in `Sidecar.cxx`

Order rule (4.2, 4.8 of the core): the effects step is the **last** step of a save and the **last** step of a restore,
after `RestoreAll` (whose `Container::vf7` kills the objects born after the frame) and after `RestoreExtra`.

1. **Save.** `GgpoSave` (line 2008), inside `if (!g_netSkipSave)`, after the HUD ring copy (last statement of the block):
   ```cpp
   if (effects.pools) { game::EvaLockGuard lock({}, effects.build.evaManager); NoteSave(effects.pools->Save(frame)); }
   ```
   The live record in `UpdateHook` (line 3691: `system.RecordAll(++g_frame)` then `RecordExtra`) gets the same line, so
   the lab's live frames are saved like netplay's. Better: one `RecordFrame(System&, DWORD)` used by both, which is the
   sidecar's own todo (no second sequence).
2. **Restore.** `RestoreFrame` (line 2085), after its last statement (the HUD cache):
   ```cpp
   if (effects.pools) { game::EvaLockGuard lock({}, effects.build.evaManager); NoteRestore(effects.pools->Restore(frame)); }
   effects.reclaim.Restored(frame);
   ```
   `reclaim.Restored` runs even when the pools are off: the container's arena restore made the objects alive again.
3. **Lab paths.** `StressCheck` (line 742) restores with its own copy of the sequence (`RestoreAll`, `RestoreRng`,
   `RestoreExtra`, twice); replace both copies with `RestoreFrame(from)` and its per-frame `RecordAll` with
   `RecordFrame`. The lab paths at lines 3008, 3253, 3274 already use `RestoreFrame`.
4. **The reclaim frame.** Before every battle update, live or re-simulated (`GameUpdate` in `UpdateHook`, `NetSimUpdate`
   in `GgpoAdvance` line 2183 and the lab loops): `effects.reclaim.BeginUpdate(<the frame whose save this update
   starts from>)` (`g_simFrame` in GGPO terms: GGPO saved frame F, the update now runs from F). Where
   `g_resimulating` is set and cleared around a re-simulated update, call `game::SetResimulating(true/false)` too
   (or replace the global with it).
5. **Logging.** `NoteSave` / `NoteRestore` log the first result other than `Saved` / `Restored` per battle with the frame
   (`effects: frame %lu over budget (%zu KiB live): restore will leave the pools live`, `effects: restore of %lu: %s`)
   and count the rest; the battle's end line: `effects: saves %u restores %u over-budget %u corrupt %u peak %zu KiB
   held %zu reclaim-overflow %u`. None of these is fatal: effects are presentation.

### 9.4 Hooks: what is installed, what is deleted

| Install | Where | Steam | Community |
|---|---|---|---|
| `ReclaimShim` | `Vfx::Impl::Container` vftable slot 14 (a slot write; the original goes to `BindVfxReclaimHooks`) | 0xE3A424 (-> 0x87B720) | 0xE353F4 (-> 0x876550) |
| `AliveShim` | `Vfx::Impl::Actor` vftable slot 15 (original to `BindVfxReclaimHooks`) | 0xE39F70 (-> 0x49BE40) | 0xE34F40 (-> 0x49C650) |
| `ActorUpdateShim` | detour of `XG::SFTK::Actor::vf1`, the function `PatchDecorResim` already finds by its bytes | 0x4779C0 | 0x478150 |
| DecorFx guard | detours of `Lua_Effect_Create` and `DecorFx_EcbDeleter`: during a fight frame, `pools->DisableForBattle()` and one log line | 0xB562D0, 0xB55C70 | 0xB51720, 0xB510C0 |

Slot writes check the slot's current value against the table before writing (a mismatch logs and installs nothing).

Deleted from `Sidecar.cxx`: `g_effectTick`, `EffectTickHook`, `PatchEffectTick` (lines 3510-3540) and its call (line
4856); `ActorUpdateHook`'s RTTI test and the `std::unordered_map` (lines 3541-3575) become `PatchDecorResim`'s detour
pointing at `game::ActorUpdateShim` (or the function moves to the frame driver with the rest); the switches
`SFXT_EFFECT_RESIM` and `SFXT_DECOR_RESIM` go (`SFXT_EFFECTS=0`, read once into the dev options, is the one A/B switch:
it skips `Open`, which leaves the game's own re-tick).

No render-thread hold is needed (8.a, 8.b): the render thread executes command lists only. `EvaLockGuard` is the only
synchronisation.

If the new core drives re-simulation through the engine's native replay (`DirectorMediator` slot 31, 8.h) instead of
calling `System::Update` once per frame, the call sites stay the same (save after every simulated frame's state, the
restore inside the load); `SetResimulating(true)` then has to cover the substeps of that one update, which the core
owns.

### 9.5 Acceptance in the game

All runs on the laptop under its guard lock; display runs need `~/ai/model-mode.sh off` first.

1. **Lab depth 7** (`SFXT_LAB=7`, fireball bots): a hit spark plays its whole life: the `eva: ecb` lines of experiment 3
   show `ticks == vfx` for every Ecb, and the histogram of (ticks, vfx) equals a depth-0 run of the same script.
2. **Background once per frame:** experiment 4's `eva: decor net steps/frame 1.00` over 600 frames at depth 7, with
   decor models on live frames only (`PresentationActors`).
3. **Consistency after every restore** (experiment 5, lab only): free stacks without duplicates, live list count equal to
   the walked count, every Vfx particle visual's Ecb (+0x108) live in the pools (**dangling 0**), orphans 0.
4. **Two copies, delay 0** (Proton, direct pair, Ryu mirror fireballs, 10 matches): the full fireball trail and the
   sparks' tails on the rolling copy (recorded window, frames stepped around a hit), and the `net: final frame N
   checksum` lines equal on both copies.
5. **No pool leak over 10 matches:** the three pools' `used` (+0x20, +0x38, +0x50 of the manager) logged at every
   battle end return to the post-load baseline, and the reclaim's `held` and `reclaim-overflow` stay at 0 between
   battles.
