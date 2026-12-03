# State coverage: what the battle update writes against what the rollback core saves and hashes

Package B5 of EMBER_ROLLBACK_CORE.md (section 8, the coverage audit; open question X7), done statically on
2026-12-03, branch `ember/coverage` (from `ember/game` 1c986f48). It replaces "find the next missing word from the next
in-game mismatch" with a table: every piece of memory one call of the battle System's update (Steam 0x831140 /
Community 0x82BF50) can write, attributed to the object that owns it, and checked against the memento records and
restores, the gap list (E1-E9), FlowState (E10) and the hash masks. The machine-readable form is
`tools/coverage/state_coverage.json`; `tools/coverage/check_coverage.py` fails while the MISSING list is not empty or
when the code's extras or masks change under the table. Nothing in `src/` changed: the list below is for the
engineers who own `src/game/battle` and the lab.

Addresses are Steam unless marked C (Community); offsets are the same in both builds. The Community address of any
Steam function is in `D:\sfxt-re\corpus\names-community.tsv`.

## 1. Results in short

- **Reach.** 4,748 functions from one `System::Update` (FRaccie's count: 4,686), 2,347 of them entered as virtual
  targets with a known class, 23,658 call sites, 141 functions not entered on purpose (81 library, 50 data, the native
  rollback's mode-2 paths, the excluded namespaces). 2 of the 4,748 do not decompile.
- **Attribution.** 65,404 write facts: 4,435 land on a class field directly, 15,261 through one of its pointer fields,
  365 at a run-time index; 2,224 on globals; 7,207 through a pointer a call returned and 35,912 through locals, loop
  variables or other pointers of unknown origin (13,388 of these are plain stack writes). 372 owners: 306 classes, 66
  pointees named by path.
- **Verdicts (4-byte words written by the update, class owners and named pointees).** covered 1,365; presentation 975;
  lifecycle (constructors, destructors, vftable words) 540; flow scene 251; actor header 80; registry (memento ring
  keys) 111; live by design 7; excluded (ReplayIO, E11) 833; unknown (no reader found) 108; **MISSING 126 words in 89
  ranges**, 16 of them flagged as context mixing (section 3). Counted only: 1.74 million words written into pointees
  of unknown class (std containers, control blocks, the Eva pools' buffers), 163,885 into loaded resources, 351 past a
  class's known size.
- **Globals.** 1,098 global words written: 8 owned by another module (the sim RNG seed, the effects manager, the
  cue sheets), 60 init-once guards, 716 written but never read in the update, 122 read only by their writers, **192 read
  by another function**. FRaccie's "18 globals" was the same set filtered harder (written and read in different
  functions, CRT and init-once statics removed); the 192 here are dominated by the allocator (S 0x7929A0 and its
  statistics, read by `GameMementoKey::ClearKey`), the Eva draw context and node pools (0x12F1xxx..0x1305xxx,
  0x1311xxx: presentation), the CRT and the sound manager (0x11D1060..0x11D10BC). None is gameplay state: section (b).
- **Already-known findings reproduced.** 13 of 21 checks reproduced, 4 partly, 4 missed, each with its reason in the
  cross-check table: all three of the lab's control words [13] [14] [15], the DecorFx actors, all four of the
  determinism log's constructor leftovers it names (C1's three fighter words exactly, C3's motion words), E1, E2, E3,
  E6, E7. E4 is "missed" because it is not a gap (finding F2).

## 2. Findings, most important first

**F1. The update control struct holds more state than E6 saves.** System +0x54 (BattleObjects `kControl`; the same
struct as DirectorMediator +0x3C). Written and read in the update, in no memento, outside E6 (+0x14..+0x1C):

| word | offset | writer | reader | meaning |
|---|---|---|---|---|
| [4] | +0x10 | DirectorMediator slot 16 (S 0xB60070) sets 1; `System::Update` clears it | `System::Update` | round restart request: consumed the next update (transient, but a save between set and use would lose it) |
| [7] | +0x1C | DirectorMediator slot 21 (S 0xB60010) | DirectorMediator slot 25 (S 0xB5FD30) | **new**: a value someone sets through the mediator and reads back; not in E6 |
| [8]..[11] | +0x20..+0x2C | `System::Update` (1, 1, 0, 0 at the end of every update) | `System::Update`, mediator slots 29, 32 | substep counts and the replay flag: rewritten every update (lab: no carried state) |
| [12] | +0x30 | `System::Update`, System slot 1 | System slot 4 (the draw) | draw skip: presentation, cleared by a round reset |
| [13] | +0x34 | `System::Update` | `System::Update` | slow-motion counter (lab) |
| [14] | +0x38 | DirectorMediator slot 36 (S 0xB5F890) | `System::Update`, slot 37 | slow-motion divider (lab) |
| [15] | +0x3C | DirectorMediator slot 38 | slot 39, System slot 4 | flag bits (lab) |

Save +0x10..+0x40 as one region (E6 widened) and the struct is whole; [8]..[11] are harmless to restore.

**F2. E4 is not a gap, and the base actor's real unsaved block is elsewhere.** The base memento of every
`Action::Actor` (record S 0x88CF00, restore S 0x88CE80) runs with `this` = the IMementoable subobject at +0x54 and
copies its +0x0C..+0x50, i.e. **object +0x60..+0xA4, the whole timer block** E4 saves again (the derived records,
e.g. the projectile's S 0xB53700, do `this - 84` for their own fields; the base one does not). FRaccie's
`ActorTimers.hxx` read the base record's offsets as object offsets: its "memento copies +0x0C..+0x50, timers
+0x60..+0xA4 unsaved" is the same block counted twice. E4 costs nothing and does no harm (it restores the bytes the
memento already restored), but it fixed nothing either: the Beta 4/5 projectile desync was the camera clamp
(ROLLBACK_STABILITY 4c). What is really outside every memento is object +0x0C..+0x54, the `XG::SFTK::Actor` header
(name string, job links, component vector, mediator weak_ptr): written in the update only by lifecycle code ("actor
header" rows, 80 words). X7's candidates: +0x50 is the mediator weak_ptr's control word (lifecycle), +0x54 the
IMementoable vftable, +0x58..+0x60 `Action::Actor`'s own first fields (+0x5C is written by the fighter's slot 2, no
reader found); +0xA4..+0xB0 in the fighter and +0xA4..+0xC0 in the projectile (+0xB4 aside, which its record copies)
show no update write at all.

**F3. The input director's words past its rings.** Input::Detail::Director +0x200D4..+0x200DC, +0x200FC..+0x2010C,
+0x20110, +0x2011C..+0x20124 are written and read by the director's own functions (S 0x4EDEC0, 0x829150, 0x4EDFB0,
0x827630, 0x827F30, 0x829A10, 0x828230, 0x827A80) and saved by nothing: the memento is the rings (+0xB4, 0x20020
bytes, ending at +0x200D4) and E1 is +0x10..+0x100. +0x2010C (the native record flag) and +0x20110 (the rollback
request) are mode-2 words; the others need one look each, starting with +0x200D4 (right after the rings: a ring
cursor would desync inputs at the first rollback that crosses a press, unless it is derived from the frame +0x58 that
E1 restores).

**F4. Fighter components with fields their mementos do not copy.**
- `Chara::Detail::CommandComponent` +0x2C..+0x48 (reset by its slot 21, read by S 0x8BFDC0, 0x8BFF70, 0x8C2430,
  0xB142B0, 0xB14220) and +0x64 (slots 9, 11): the command interpreter's state. Its memento is reached through the
  fighter's record and the component table (limit 1), so "no" here means "no record of it found": check first.
- Every `UniqueControlComponent` +0x6C (slot 9) and ALS +0x70: the memento copies +0x1C..+0x6C (20 words).
- `Chara::Detail::StatusComponent` +0x18..+0x20 (S 0x8A7220; read by S 0x4898B0, 0x4D7B40).
- `Chara::Detail::TriggerHolder` +0x18, +0x28; `Action::BodyHolder` +0x18; `Action::AttackHolder` +0x14, +0xA0;
  `Action::HitHolder` +0x14: written and read by their own slots 1-4.
- `Chara::Detail::SightControlComponent` +0xB0..+0xD8 (its slot 3 only): look-at state, most likely presentation.

**F5. Items.** `ItemActor_BLR_Claw` and `_Mask` +0x198, +0x1A0 (their slot 3; read by `ItemActor` slot 2): the item
memento copies +0x60..+0x190. The item factories (+0x8..+0x18) and `ItemCoordinator::Factory` (+0xC, +0x4C) keep spawn
bookkeeping written and read during the update.

**F6. Coordinators and the projectile.** `Chara::Detail::Coordinator` and `Projectile::Detail::Coordinator` +0x58..+0x64
(S 0x477D40, 0x4980A0; read by their slots 2/3 and `Projectile::Detail::AliveState` slot 6), `Chara::Detail::Coordinator`
+0xB8 (its slot 26); `Projectile::Detail::Actor` +0x114 (S 0x498860: the state pointer's control block, most likely a
shared_ptr's second word: lifecycle).

**F7. Not netplay-relevant but listed:** `AI::Detail::Actor` +0x58, +0x6C, +0xA0..+0xAC, +0xB4 (the CPU player; masked
in Peers anyway), `Training::Director` +0xAC..+0xBC (training mode), the flow factories (`Flow::Common::*Factory` +0x4,
+0x14).

**F8. Stage effects (lab, confirmed).** `DecorFx::Detail::Actor` (58 words) and `Decor::Detail::Actor` are written in
the update and in no memento; presentation, handled by the effects module's DecorFx guard.

**F9. Heap leftovers (determinism C1, C3, C5).** The fighter's constructor tree (S 0x8DD170 / 0x8DD8F0) writes every
saved word but five: +0x14, +0x17C, **+0x1C48, +0x36A4, +0x371C** (C1's three words, found without a second
process). +0x14 and +0x17C are new: +0x14 is in the actor header (not saved: harmless), +0x17C is inside the fighter's
memento copy (+0xB0..+0x1C30) and is not written by the update either: a fourth padding word for the Peers mask. The
item actors' and the `ActionComponent`s' lists are long because their setup runs outside the constructor (limit 7).
C5 (fighter memento +0x1D24) is past the fighter's own copy, in a component's sub-memento: not mappable by this method.

**F10. Pointer words inside saved ranges.** Section (e) lists 125 ranges where the update writes a pointer inside a
memento or an extra, with their hash status; every heap-pointer word of a ring class that is hashed in Peers ("L+P")
is a candidate for the Peers mask the determinism runs have not hit yet.

## 3. How it was made

1. **Corpus** (`D:\sfxt-re\corpus`, README there): both databases decompiled to text on the laptop with idalib (IDA 9.5),
   one file per function plus an index; 37,796 Steam and 38,057 Community functions, 132 and 138 Hex-Rays failures,
   4 min 20 s with 4 workers per database (40 functions/s per worker on the first 500: an estimate of 16 min each for
   one worker), 182 MB of text per side. Steam names carried to Community for 33,055 functions (86.9 %; 82.7 % of the
   9,246 named Steam functions), checked against the 31 address-table pairs: 30 equal, 1 swapped sibling.
2. **Summaries** (`D:\sfxt-re\tools\coverage\summarize.py`): each function's Hex-Rays ctree, every memory write, read,
   call and copy with its address as an abstract value: argument + offset, global + offset, pointer loaded from such
   an address, call result, run-time index, stack slot. Hex-Rays drops register arguments at call sites when a
   callee's prototype is unknown, so two type passes give every reached function (and every fallback candidate) the
   prototype its own decompilation derives, in a private copy of the database that is never saved.
3. **Reach** (`reach.py`): from `System::Update` with `this` = System. A virtual call through an object of known class
   goes to that class's slot; through an unknown object, to that slot of every battle class whose prototype takes the
   same number of arguments (FRaccie's rule, narrowed: 1.29 million candidate edges dropped). Every virtual target is
   a root whose `this` is its vftable's class. Not entered: library code, menus, network, replay channel, store, HUD,
   the other modes' flows, the online input states, the native rollback's mode-2 paths (DirectorMediator slots 26-31,
   the online pre-update check), and memento records and restores.
4. **Effects, bottom-up**: each function's writes and reads in terms of its own arguments, its callees' effects
   mapped through each call's argument expressions, values travelling with writes; a pointer a callee stores into a
   caller's stack slot (weak_ptr::lock S 0x452F00 / 0x4E3A10 / 0x549180 into a local shared_ptr: the pattern behind
   every mediator call) resolves the caller's later uses of that slot. At each root the effects on `this` become
   (class, offset), effects through a pointer field (class->+field, offset).
5. **Mementos**: every memento-table class's IMementoable slot 3 (record) and slot 4 (restore), plus classes with a
   nested `::Memento` whose record copies at least four words (GemControlComponent), as roots with argument 1 = the
   memento: what each reads from and writes to its object, and the object -> memento map from their copies (for the
   masks, which are in memento offsets).
6. **Constructors**: every function that stores a battle vftable at `this`, its tree's writes, and the sizes its
   callers allocate.
7. **The table** (`tools/coverage/coverage_table.py`, stdlib only): the gap list, FlowState and the masks read from the
   source (`declared.py`), every word classified, the cross-check against the lab and determinism logs, the JSON and
   the generated sections below (`report.py`).

## 4. The tables

Generated by `tools/coverage/coverage_table.py --md` from the facts of the run logged in section 6; every row is also
in `tools/coverage/state_coverage.json`. Owner names are RTTI names without `XG::SFTK::Battle::`; `A->+0xNN` is the
object A's pointer field +0xNN points at. Verdicts:

| verdict | meaning |
|---|---|
| covered | a memento record or restore copies the word (`record`/`restore`: only that side was seen), or a gap-list region holds it |
| live (kept by design) | one of a gap region's live words (FighterTail's, the motion block's Action pointer) |
| registry | a memento ring key (`GameMementoKey`, 0x18 bytes) |
| presentation | a presentation class (Vfx, Light, BlackOut, View, Camera, ColorFade, Decor, DecorFx, Sound, Screen, RenderPass, Field, visual and sound components), or only presentation code reads it |
| lifecycle / image pointer / actor header | written only by constructors and destructors, a vftable or static pointer, or `XG::SFTK::Actor`'s own +0x0..+0x54 |
| flow scene | a `Flow::*` scene object: FlowState's exit/enter and R34 (loads target Fight frames only) handle it |
| excluded | `Battle::ReplayIO` (E11: idle offline, asserted at Bind) |
| memento object | the save's own storage |
| MISSING | none of the above, a gameplay class, read back by gameplay code in the update |
| unknown | none of the above and no reader found in the update |

Why the cross-check's misses and partial hits happened (the measure of how far the table can be trusted):

- **E4 missed**: not a gap; the base memento copies the block (F2).
- **E5, E8 missed**: their owners (the time state behind a locked weak_ptr in a virtual call's out parameter, the
  voice component behind a Community-only getter) are not attributable statically (limit 1); their ranges come from the
  code, unconfirmed.
- **C5 missed**: fighter memento +0x1D24 lies past the fighter's own copy (memento +0x60..+0x1BF8), inside a component
  sub-memento the fighter's record reaches through its component table (limit 1).
- **Vfx unlink partly**: the only writer of the container's list words found is the list clear S 0x49CC50 (from the
  container's slots 5 and 23 and its constructor); the per-object unlink writes list nodes through pointers of unknown
  origin (limit 1). The lab's one-shot return-address log in AliveShim stays the way to find it.
- **C6 partly**: the constructor scan finds the EmRandom vftable stored at fighter +0x1C28 (seed +0x1C2C) and AI
  +0x210 (seed +0x214), none in projectiles (C6's "the real ones are the fighters'"); Decor::RemixComponent's
  (+0x28) and the five unnamed constructors are not in a constructor tree the scan followed.
- **C2/C3 pointers partly**: two pointer words of the motion block are seen written (+0x820, +0x8AC); the rest are set
  by the constructor through the track records' own constructors.

<!-- generated by tools/coverage/coverage_table.py --md; do not edit by hand -->

### (a) Per class

One block per owner the update writes (a class by its RTTI name, or `Class->+0xNN`, the object a pointer field of that class points at, when the alias table names it). Covered ranges are counted, not listed; every MISSING, unknown and live range is a row (the rest are counted; state_coverage.json has every row). Columns: offset range | written by | in memento (yes = record and restore, record / restore = only that side seen) | in an extra | hashed (L+P both scopes, L only, no, owner entry = inside the owner's ring entry, - not saved) | verdict | gameplay readers in the update.

**AI::ActorFactory**: image pointer (vftable or static: lifecycle) 1

**AI::Detail::Actor**: MISSING 6, lifecycle (written only by constructors/destructors) 7, image pointer (vftable or static: lifecycle) 2, actor header 9, outside the class (context mixing) 50, registry 5, covered 14
covered words: 14 in 8 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x58 | AI::Detail::Actor::vf11 | no |  | - | MISSING | AI::Detail::Actor::vf11, AI::Detail::Actor::vf4 |
| +0x6C | AI::Detail::Actor::vf11, AI::Detail::Actor::vf4 | no |  | - | MISSING | AI::Detail::Actor::vf11, AI::Detail::Actor::vf4 |
| +0xA0 | sub_413C70, sub_8579E0 | no |  | - | MISSING | AI::Detail::Actor::vf11, sub_8579E0 |
| +0xA4 | sub_4136F0, sub_413C70 +1 | no |  | - | MISSING | AI::Detail::Actor::vf11, sub_8579E0 |
| +0xA8 | sub_413C70, sub_8579E0 | no |  | - | MISSING | sub_4136F0, sub_80E470 |
| +0xB4 | AI::Detail::Actor::vf12 | no |  | - | MISSING | sub_B53570 |

**AI::Detail::Actor::Memento**: memento object (the save's own storage) 1

**Action::Action::BAC::UBODY::V?$RectangleData::?$DataHolder**: lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 1

**Action::Action::BAC::UTRIGGER::V?$Data::?$DataHolder**: lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 1

**Action::Action::VAttackData::?$DataHolder**: lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 1

**Action::Action::VHitData::?$DataHolder**: lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 1

**Action::Actor**: lifecycle (written only by constructors/destructors) 9, image pointer (vftable or static: lifecycle) 1

**Action::Actor::Memento**: memento object (the save's own storage) 1

**Action::ActorType**: MISSING 2, unknown (no reader found) 1, image pointer (vftable or static: lifecycle) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x4 | XG::SFTK::Prop::Enumeration::vf0 | no |  | - | MISSING | XG::SFTK::Prop::Enumeration::vf0 |
| +0x14 | XG::SFTK::Prop::Enumeration::vf0 | no |  | - | unknown (no reader found) |  |
| +0x18 | XG::SFTK::Prop::Enumeration::vf0 | no |  | - | MISSING | XG::SFTK::Prop::Enumeration::vf0 |

**Action::AttackHolder**: MISSING 2, unknown (no reader found) 37, lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x14 | Action::AttackHolder::vf1, Action::AttackHolder::vf2 | no |  | - | MISSING | Action::AttackHolder::vf4 |
| +0x18..+0x98 | sub_497870 | no |  | - | unknown (no reader found) |  |
| +0x98 | Action::AttackHolder::vf1, Action::AttackHolder::vf3 +1 | no |  | - | unknown (no reader found) |  |
| +0xA0 | Action::AttackHolder::vf1, Action::AttackHolder::vf3 | no |  | - | MISSING | Action::AttackHolder::vf1, Action::AttackHolder::vf3 |
| +0x104..+0x10C | Action::AttackHolder::vf7 | no |  | - | unknown (no reader found) |  |
| +0x10C..+0x114 | Action::AttackHolder::vf1 | no |  | - | unknown (no reader found) |  |

**Action::AttributeParam**: image pointer (vftable or static: lifecycle) 1

**Action::AttributeType**: MISSING 2, unknown (no reader found) 1, image pointer (vftable or static: lifecycle) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x4 | XG::SFTK::Prop::Enumeration::vf0 | no |  | - | MISSING | XG::SFTK::Prop::Enumeration::vf0 |
| +0x14 | XG::SFTK::Prop::Enumeration::vf0 | no |  | - | unknown (no reader found) |  |
| +0x18 | XG::SFTK::Prop::Enumeration::vf0 | no |  | - | MISSING | XG::SFTK::Prop::Enumeration::vf0 |

**Action::BAC::$00USPEED::?$DataParam**: image pointer (vftable or static: lifecycle) 1

**Action::BAC::$01USWITCH::?$DataParam**: image pointer (vftable or static: lifecycle) 1

**Action::BAC::$02USTEER::?$DataParam**: image pointer (vftable or static: lifecycle) 1

**Action::BAC::$03UTRIGGER::?$DataParam**: image pointer (vftable or static: lifecycle) 1

**Action::BAC::$06UATTACK::?$DataParam**: image pointer (vftable or static: lifecycle) 1

**Action::BAC::$07UHIT::?$DataParam**: image pointer (vftable or static: lifecycle) 1

**Action::BAC::$08UBODY::?$DataParam**: image pointer (vftable or static: lifecycle) 1

**Action::BAC::UBRANCH::$0A::?$DataParam**: image pointer (vftable or static: lifecycle) 1

**Action::BodyHolder**: MISSING 1, lifecycle (written only by constructors/destructors) 5, image pointer (vftable or static: lifecycle) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x18 | Action::BodyHolder::vf1, Action::BodyHolder::vf3 +2 | no |  | - | MISSING | Action::BodyHolder::vf1, Action::BodyHolder::vf3 +1 |

**Action::Component**: lifecycle (written only by constructors/destructors) 1, image pointer (vftable or static: lifecycle) 1

**Action::Component**: lifecycle (written only by constructors/destructors) 2, image pointer (vftable or static: lifecycle) 5, covered 34
covered words: 34 in 27 ranges (memento)

**Action::Engine**: image pointer (vftable or static: lifecycle) 1, covered 1
covered words: 1 in 1 ranges (memento)

**Action::Engine::Impl**: MISSING 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x0 | IMementoable_____::vf5 | no |  | - | MISSING | XG::SFTK::Action::Engine::Impl::vf2 |

**Action::Engine::Impl::Memento**: memento object (the save's own storage) 1

**Action::EventMessage**: image pointer (vftable or static: lifecycle) 1

**Action::EventParam**: image pointer (vftable or static: lifecycle) 1

**Action::HitHolder**: MISSING 1, unknown (no reader found) 32, lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x14 | Action::HitHolder::vf1, Action::HitHolder::vf2 | no |  | - | MISSING | Action::HitHolder::vf4 |
| +0x18..+0x98 | sub_497870 | no |  | - | unknown (no reader found) |  |

**Action::IActionable**: unknown (no reader found) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x0 | XG::SFTK::Action::IActionable::vf5 | no |  | - | unknown (no reader found) |  |

**Action::MMergeParam**: image pointer (vftable or static: lifecycle) 1

**Action::MotionParam**: image pointer (vftable or static: lifecycle) 1

**Action::SoundControlComponent**: presentation 1

**Action::SoundCueSheetComponentFactory**: presentation 3

**Action::SoundParam**: image pointer (vftable or static: lifecycle) 1

**Actor**: lifecycle (written only by constructors/destructors) 7, image pointer (vftable or static: lifecycle) 1

**Actor**: lifecycle (written only by constructors/destructors) 8, image pointer (vftable or static: lifecycle) 1

**ActorComponent**: image pointer (vftable or static: lifecycle) 1

**ActorFactory**: image pointer (vftable or static: lifecycle) 1

**Analysis::Director**: lifecycle (written only by constructors/destructors) 9, image pointer (vftable or static: lifecycle) 1

**BlackOut::Director**: presentation 11, registry 5, covered 4
covered words: 4 in 1 ranges (memento)

**BlackOut::Director::Memento**: memento object (the save's own storage) 6

**Camera::ActorFactory**: presentation 1

**Camera::Detail::Actor**: presentation 45

**Chara::Actor**: lifecycle (written only by constructors/destructors) 8, image pointer (vftable or static: lifecycle) 2

**Chara::ActorFactory**: lifecycle (written only by constructors/destructors) 1, image pointer (vftable or static: lifecycle) 1

**Chara::AttackMessage**: lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 1

**Chara::CommandSequencer**: image pointer (vftable or static: lifecycle) 1, covered 1
covered words: 1 in 1 ranges (memento)

**Chara::CoordinatorFactory**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::ALS::UniqueControlComponent**: MISSING 2, lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 2, covered 1
covered words: 1 in 1 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x6C | Chara::Detail::UniqueControlComponent::vf9 | no |  | - | MISSING | Chara::Detail::UniqueControlComponent::vf9 |
| +0x70 | Chara::Detail::ALS::UniqueControlComponent::vf9 | no |  | - | MISSING | Chara::Detail::ALS::UniqueControlComponent::vf9 |

**Chara::Detail::ActionComponent**: lifecycle (written only by constructors/destructors) 2, image pointer (vftable or static: lifecycle) 7, covered 60
covered words: 60 in 47 ranges (E E3, memento)

**Chara::Detail::Actor**: unknown (no reader found) 1, lifecycle (written only by constructors/destructors) 2, image pointer (vftable or static: lifecycle) 2, actor header 11, live (kept by design) 7, registry 5, covered 445
covered words: 445 in 83 ranges (E E2, E E2 live, E E4, memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x5C | Chara::Detail::Actor::vf2 | no |  | - | unknown (no reader found) |  |
| +0x1C3C | sub_4E9310, sub_8DD170 | no | E2 live | - | live (kept by design) | Chara::Detail::Actor::vf24, Chara::Detail::Actor::vf25 +2 |
| +0x1C40 | sub_4E9310, sub_534B30 +1 | no | E2 live | - | live (kept by design) | Chara::Detail::Actor::vf24, Chara::Detail::Actor::vf25 +1 |
| +0x1C44 | sub_4E9310, sub_8DD170 | no | E2 live | - | live (kept by design) | sub_534B30 |
| +0x3694 | sub_47F680 | no | E2 live | - | live (kept by design) | sub_47F680, sub_8ADAC0 +1 |
| +0x3698..+0x36A4 | sub_8DD170 | no | E2 live | - | live (kept by design) | sub_8ADAC0, sub_8DD170 |

**Chara::Detail::Actor::Memento**: memento object (the save's own storage) 2

**Chara::Detail::AssaultState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::BLR::UniqueControlComponent**: lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 2, covered 1
covered words: 1 in 1 ranges (memento)

**Chara::Detail::BackdashState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::BackwardState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::BlowState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::BoundState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::CDY::UniqueControlComponent**: lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 2, covered 1
covered words: 1 in 1 ranges (memento)

**Chara::Detail::CommandComponent**: MISSING 8, unknown (no reader found) 1, lifecycle (written only by constructors/destructors) 5, image pointer (vftable or static: lifecycle) 2

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x2C | Chara::Detail::CommandComponent::vf21, sub_8BFDC0 +1 | no |  | - | MISSING | sub_8BFDC0, sub_8C2430 |
| +0x30 | Chara::Detail::CommandComponent::vf21, sub_8C2070 | no |  | - | MISSING | sub_8C2430, sub_B142B0 |
| +0x34 | Chara::Detail::CommandComponent::vf21, sub_8BFF70 +1 | no |  | - | MISSING | sub_8BFDC0, sub_8BFF70 |
| +0x38 | Chara::Detail::CommandComponent::vf21, sub_8BFDC0 +1 | no |  | - | unknown (no reader found) |  |
| +0x3C | Chara::Detail::CommandComponent::vf21, sub_8BFDC0 +1 | no |  | - | MISSING | sub_8BFDC0, sub_8BFF70 +1 |
| +0x40 | Chara::Detail::CommandComponent::vf21, sub_8C2070 | no |  | - | MISSING | sub_B14220 |
| +0x44 | Chara::Detail::CommandComponent::vf21, sub_8C2430 | no |  | - | MISSING | sub_8BFF70 |
| +0x48 | Chara::Detail::CommandComponent::vf21, sub_8BFDC0 +1 | no |  | - | MISSING | sub_8C2430 |
| +0x64 | Chara::Detail::CommandComponent::vf11, Chara::Detail::CommandComponent::vf9 | no |  | - | MISSING | Chara::Detail::CommandComponent::vf11, Chara::Detail::CommandComponent::vf9 |

**Chara::Detail::CommandComponent::Memento**: memento object (the save's own storage) 1

**Chara::Detail::CommandSequencer**: lifecycle (written only by constructors/destructors) 5, image pointer (vftable or static: lifecycle) 1

**Chara::Detail::CommandSequencer::Memento**: memento object (the save's own storage) 1

**Chara::Detail::Coordinator**: MISSING 10, unknown (no reader found) 4, lifecycle (written only by constructors/destructors) 5, image pointer (vftable or static: lifecycle) 2, actor header 9, outside the class (context mixing) 50, registry 5, covered 14
covered words: 14 in 8 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x58 | sub_477D40, sub_47E450 | no |  | - | MISSING | Chara::Detail::Coordinator::vf2, Chara::Detail::Coordinator::vf3 +4 |
| +0x5C | Chara::Detail::Coordinator::vf3, sub_477D40 +1 | no |  | - | MISSING | Chara::Detail::Coordinator::vf2, Chara::Detail::Coordinator::vf3 +4 |
| +0x60 | sub_477D40, sub_47E450 | no |  | - | MISSING | Projectile::Detail::AliveState::vf6, sub_485890 |
| +0xB8 | Chara::Detail::Coordinator::vf26 | no |  | - | MISSING | Chara::Detail::Coordinator::vf2 |
| +0xF0..+0x100 | sub_886D30 | no |  | - | MISSING | Projectile::Detail::SuspendState::vf6, sub_885C20 +1 |
| +0x124 | sub_B54F70 | no |  | - | unknown (no reader found) |  |
| +0x130 | Chara::Detail::RingInState::vf16 | no |  | - | MISSING | Chara::Detail::RingOutState::vf16 |
| +0x134 | Chara::Detail::RingInState::vf16 | no |  | - | unknown (no reader found) |  |
| +0x138 | Chara::Detail::RingInState::vf16 | no |  | - | MISSING | Chara::Detail::AssaultState::vf16 |
| +0x13C | Chara::Detail::RingInState::vf16 | no |  | - | unknown (no reader found) |  |
| +0x170 | Chara::Detail::ForwardState::vf16 | no |  | - | unknown (no reader found) |  |

**Chara::Detail::Coordinator::Memento**: memento object (the save's own storage) 7

**Chara::Detail::CrouchState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::CrouchToStandState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::DashState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::DownState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::ForwardState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::GUL::UniqueControlComponent**: MISSING 1, lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 2, covered 1
covered words: 1 in 1 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x6C | Chara::Detail::UniqueControlComponent::vf9 | no |  | - | MISSING | Chara::Detail::UniqueControlComponent::vf9 |

**Chara::Detail::Gadget**: lifecycle (written only by constructors/destructors) 8, image pointer (vftable or static: lifecycle) 1

**Chara::Detail::GadgetComponent**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::GemControlComponent**: image pointer (vftable or static: lifecycle) 1, covered 159
covered words: 159 in 6 ranges (memento)

**Chara::Detail::GemControlComponent::Memento**: memento object (the save's own storage) 3

**Chara::Detail::GroundTouchControlComponent**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::GuardCState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::GuardSState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::GuardState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::HEI::UniqueControlComponent**: lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 2, covered 1
covered words: 1 in 1 ranges (memento)

**Chara::Detail::HitState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::JRI::UniqueControlComponent**: MISSING 1, lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 2, covered 1
covered words: 1 in 1 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x6C | Chara::Detail::UniqueControlComponent::vf9 | no |  | - | MISSING | Chara::Detail::UniqueControlComponent::vf9 |

**Chara::Detail::JumpState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::LandingState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::LocationComponent**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::OGR::UniqueControlComponent**: MISSING 1, lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 2, covered 1
covered words: 1 in 1 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x6C | Chara::Detail::UniqueControlComponent::vf9 | no |  | - | MISSING | Chara::Detail::UniqueControlComponent::vf9 |

**Chara::Detail::PSN::UniqueControlComponent**: MISSING 1, lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 2, covered 1
covered words: 1 in 1 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x6C | Chara::Detail::UniqueControlComponent::vf9 | no |  | - | MISSING | Chara::Detail::UniqueControlComponent::vf9 |

**Chara::Detail::RAV::UniqueControlComponent**: MISSING 1, lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 2, covered 1
covered words: 1 in 1 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x6C | Chara::Detail::UniqueControlComponent::vf9 | no |  | - | MISSING | Chara::Detail::UniqueControlComponent::vf9 |

**Chara::Detail::RLN::UniqueControlComponent**: MISSING 1, lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 2, covered 1
covered words: 1 in 1 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x6C | Chara::Detail::UniqueControlComponent::vf9 | no |  | - | MISSING | Chara::Detail::UniqueControlComponent::vf9 |

**Chara::Detail::RingInState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::RingOutState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::RiseBState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::RiseFState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::RiseNState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::SequenceState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::SightControlComponent**: MISSING 10, image pointer (vftable or static: lifecycle) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0xB0..+0xD8 | Chara::Detail::SightControlComponent::vf3 | no |  | - | MISSING | Chara::Detail::SightControlComponent::vf3 |

**Chara::Detail::SkillState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::SoundControlComponent**: presentation 1

**Chara::Detail::SoundCueSheetComponentFactory**: presentation 19

**Chara::Detail::StandState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::StandToCrouchState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::StateMachine**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::StatusComponent**: MISSING 2, image pointer (vftable or static: lifecycle) 2, covered 3
covered words: 3 in 3 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x18..+0x20 | sub_8A7220 | no |  | - | MISSING | sub_4898B0, sub_4D7B40 |

**Chara::Detail::StatusComponent::Memento**: memento object (the save's own storage) 1

**Chara::Detail::TakeoffState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::TriggerHolder**: MISSING 2, lifecycle (written only by constructors/destructors) 7, image pointer (vftable or static: lifecycle) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x18 | Chara::Detail::TriggerHolder::vf1, Chara::Detail::TriggerHolder::vf3 +1 | no |  | - | MISSING | Chara::Detail::TriggerHolder::vf1, Chara::Detail::TriggerHolder::vf3 |
| +0x28 | Chara::Detail::TriggerHolder::vf1, Chara::Detail::TriggerHolder::vf3 +1 | no |  | - | MISSING | Chara::Detail::TriggerHolder::vf1, Chara::Detail::TriggerHolder::vf3 |

**Chara::Detail::TurnCState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::TurnSState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::TurnWState**: image pointer (vftable or static: lifecycle) 1

**Chara::Detail::UniqueControlComponent**: MISSING 1, lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 2, covered 1
covered words: 1 in 1 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x6C | Chara::Detail::UniqueControlComponent::vf9 | no |  | - | MISSING | Chara::Detail::UniqueControlComponent::vf9 |

**Chara::Detail::UniqueControlComponent::Memento**: memento object (the save's own storage) 1

**Chara::Detail::VFXTargetComponent**: presentation 1

**Chara::Detail::VisualComponent**: presentation 1

**Chara::Detail::YOS::UniqueControlComponent**: MISSING 1, lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 2, covered 1
covered words: 1 in 1 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x6C | Chara::Detail::UniqueControlComponent::vf9 | no |  | - | MISSING | Chara::Detail::UniqueControlComponent::vf9 |

**Chara::GemMessage**: lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 1

**Chara::Message**: lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 1

**Chara::SkillMessage**: lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 1

**Chara::StatusComponent**: image pointer (vftable or static: lifecycle) 1

**Chara::TriggerMessage**: lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 1

**ColorFadeComponent**: presentation 4

**ColorFadeComponent::Memento**: memento object (the save's own storage) 2

**Command::Component**: image pointer (vftable or static: lifecycle) 1

**Command::Controller**: unknown (no reader found) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x0 | IMementoable_____::vf5 | no |  | - | unknown (no reader found) |  |

**Command::Detail::Controller**: image pointer (vftable or static: lifecycle) 2, covered 3
covered words: 3 in 1 ranges (memento)

**Command::Detail::Controller::Memento**: memento object (the save's own storage) 4

**Decor::ActorFactory**: presentation 1

**Decor::Behavior**: presentation 2

**Decor::Collider**: presentation 1

**Decor::CollisionComponent**: presentation 2

**Decor::Detail::Actor**: presentation 62

**Decor::LightTargetComponent**: presentation 5

**Decor::MaterialMotionComponent**: presentation 4

**Decor::ModelComponent**: presentation 34

**Decor::MotionComponent**: presentation 7

**Decor::ReactionComponent**: presentation 31

**Decor::RemixComponent**: presentation 16

**Decor::VisualComponent**: presentation 2

**DecorFx::ActorFactory**: presentation 1

**DecorFx::Detail::Actor**: presentation 58

**DecorFx::ParticleComponent**: presentation 17

**DecorFx::VisualComponent**: presentation 1

**Detail::ActorMediator**: image pointer (vftable or static: lifecycle) 1

**Detail::DirectorMediator**: image pointer (vftable or static: lifecycle) 1

**Detail::JobManager**: actor header 10

**Detail::System**: MISSING 1, unknown (no reader found) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x0 | sub_8309F0 | no |  | - | MISSING | Detail::System::vf1, Detail::System::vf11 +1 |
| +0x5C | Detail::System::vf7 | no |  | - | unknown (no reader found) |  |

**Detail::TaskManager**: actor header 7

**Director**: lifecycle (written only by constructors/destructors) 8, image pointer (vftable or static: lifecycle) 1

**EventBrushComponent**: image pointer (vftable or static: lifecycle) 1

**Field::ActorFactory**: presentation 3

**Field::AmbientSoundComponent**: presentation 2

**Field::Detail::Actor**: presentation 27

**Field::Detail::SoundComponent**: presentation 3

**Flow::Common::Fade**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 16

**Flow::Common::FadeFactory**: MISSING 3, image pointer (vftable or static: lifecycle) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x4 | sub_4F1580 | no |  | - | MISSING | sub_4F1580 |
| +0x14..+0x1C | sub_4F1580 | no |  | - | MISSING | sub_403D00, sub_4F1580 |

**Flow::Common::Reset**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 16

**Flow::Common::ResetFactory**: MISSING 3, image pointer (vftable or static: lifecycle) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x4 | sub_4F1580 | no |  | - | MISSING | sub_4F1580 |
| +0x14..+0x1C | sub_4F1580 | no |  | - | MISSING | sub_403D00, sub_4F1580 |

**Flow::Common::Stop**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 4

**Flow::Common::Wait**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 16

**Flow::Common::WaitFactory**: MISSING 3, image pointer (vftable or static: lifecycle) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x4 | sub_4F1580 | no |  | - | MISSING | sub_4F1580 |
| +0x14..+0x1C | sub_4F1580 | no |  | - | MISSING | sub_403D00, sub_4F1580 |

**Flow::Main::Continue**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 14

**Flow::Main::Fight**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 4

**Flow::Main::Finish**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 13

**Flow::Main::FloorChangeDemo**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 13

**Flow::Main::GameOver**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 13

**Flow::Main::IntroDemo**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 13

**Flow::Main::MatchDrawDemo**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 13

**Flow::Main::MatchOver**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 4

**Flow::Main::MatchRestart**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 13

**Flow::Main::MatchResultDemo**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 13

**Flow::Main::MatchStart**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 4

**Flow::Main::OutroDemo**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 13

**Flow::Main::Ready**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 13

**Flow::Main::RoundDoubleKODemo**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 13

**Flow::Main::RoundOver**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 4

**Flow::Main::RoundRestart**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 13

**Flow::Main::RoundResultDemo**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 13

**Flow::Main::RoundStart**: flow scene (FlowState: loads target Fight frames, exit/enter, R34) 13

**IReplayIO**: unknown (no reader found) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x0 | IReplayIO::vf21 | no |  | - | unknown (no reader found) |  |

**IRequestStrategy**: image pointer (vftable or static: lifecycle) 1

**ISession**: unknown (no reader found) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x0 | ISession::vf10 | no |  | - | unknown (no reader found) |  |

**ISystemOperator**: unknown (no reader found) 1, image pointer (vftable or static: lifecycle) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x0 | ISystemOperator::vf9 | no |  | - | unknown (no reader found) |  |

**Input::Detail::Director**: MISSING 9, unknown (no reader found) 5, image pointer (vftable or static: lifecycle) 1, registry 6, covered 27
covered words: 27 in 15 ranges (E E1)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x200D4..+0x200DC | sub_4EDEC0, sub_829150 | no |  | - | MISSING | sub_4EDEC0, sub_829150 |
| +0x200FC..+0x20108 | sub_4EDFB0 | no |  | - | MISSING | sub_4EDFB0, sub_827630 |
| +0x20108 | sub_828230, sub_829790 | no |  | - | MISSING | sub_829790 |
| +0x2010C | sub_828230 | no |  | - | unknown (no reader found) |  |
| +0x20110 | sub_827A80, sub_828230 | no |  | - | MISSING | sub_82A290 |
| +0x20114..+0x2011C | sub_827A80, sub_828230 | no |  | - | unknown (no reader found) |  |
| +0x2011C | sub_827F30, sub_829A10 | no |  | - | MISSING | sub_827F30, sub_829A10 |
| +0x20120 | sub_829A10 | no |  | - | MISSING | sub_827F30, sub_829A10 |
| +0x20124..+0x2012C | sub_828230 | no |  | - | unknown (no reader found) |  |

**Input::Detail::Director::Memento**: memento object (the save's own storage) 1

**Input::Detail::OfflineMainState**: image pointer (vftable or static: lifecycle) 1

**Input::Detail::OfflinePostUpdateState**: image pointer (vftable or static: lifecycle) 1

**Input::Detail::OfflinePreUpdateState**: image pointer (vftable or static: lifecycle) 1

**Input::Detail::StateMachine**: image pointer (vftable or static: lifecycle) 1

**Input::Director**: lifecycle (written only by constructors/destructors) 9, image pointer (vftable or static: lifecycle) 1

**Input::Stream**: unknown (no reader found) 2

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x0..+0x8 | Input::Stream::vf2 | no |  | - | unknown (no reader found) |  |

**ItemActor**: lifecycle (written only by constructors/destructors) 8, image pointer (vftable or static: lifecycle) 2, registry 5, covered 60
covered words: 60 in 13 ranges (memento)

**ItemActor::Memento**: memento object (the save's own storage) 1

**ItemActor_BLR_Claw**: MISSING 2, lifecycle (written only by constructors/destructors) 10, image pointer (vftable or static: lifecycle) 2, registry 5, covered 64
covered words: 64 in 14 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x198 | ItemActor_BLR_Claw::vf3 | no |  | - | MISSING | ItemActor::vf2, ItemActor_BLR_Claw::vf3 |
| +0x1A0 | ItemActor_BLR_Claw::vf3 | no |  | - | MISSING | ItemActor::vf2 |

**ItemActor_BLR_Claw::Factory**: MISSING 2, image pointer (vftable or static: lifecycle) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x8..+0x10 | sub_482B30 | no |  | - | MISSING | ItemActor_BLR_Claw::Factory::vf5, ItemActor_BLR_Claw::Factory::vf6 +2 |

**ItemActor_BLR_Mask**: MISSING 2, lifecycle (written only by constructors/destructors) 11, image pointer (vftable or static: lifecycle) 2, registry 5, covered 64
covered words: 64 in 14 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x198 | ItemActor_BLR_Mask::vf3 | no |  | - | MISSING | ItemActor::vf2, ItemActor_BLR_Mask::vf3 |
| +0x1A0 | ItemActor_BLR_Mask::vf3 | no |  | - | MISSING | ItemActor::vf2 |

**ItemActor_BLR_Mask::Factory**: MISSING 2, image pointer (vftable or static: lifecycle) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x8..+0x10 | sub_482B30 | no |  | - | MISSING | ItemActor_BLR_Mask::Factory::vf5, ItemActor_BLR_Mask::Factory::vf6 +2 |

**ItemActor_CDY_Knife**: lifecycle (written only by constructors/destructors) 8, image pointer (vftable or static: lifecycle) 2, registry 5, covered 64
covered words: 64 in 14 ranges (memento)

**ItemActor_CDY_Knife::Factory**: MISSING 4, lifecycle (written only by constructors/destructors) 2, image pointer (vftable or static: lifecycle) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x8..+0x10 | sub_482B30 | no |  | - | MISSING | ItemActor_CDY_Knife::Factory::vf5, ItemActor_CDY_Knife::Factory::vf6 +2 |
| +0x10..+0x18 | sub_482BA0 | no |  | - | MISSING | ItemActor_CDY_Knife::Factory::vf6, sub_482BA0 +1 |

**ItemCoordinator**: lifecycle (written only by constructors/destructors) 8, image pointer (vftable or static: lifecycle) 1, actor header 2

**ItemCoordinator::Factory**: MISSING 2, image pointer (vftable or static: lifecycle) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0xC | ItemCoordinator::Factory::vf4, sub_5466D0 | no |  | - | MISSING | sub_48DE70 |
| +0x4C | sub_5466D0 | no |  | - | MISSING | sub_48DE70 |

**Job**: lifecycle (written only by constructors/destructors) 1, image pointer (vftable or static: lifecycle) 1

**JobScheduler**: image pointer (vftable or static: lifecycle) 2

**JobSync**: image pointer (vftable or static: lifecycle) 1

**Light::Actor**: presentation 78

**Light::SourceComponent**: presentation 3, covered 2
covered words: 2 in 2 ranges (memento)

**Light::SourceComponent::Memento**: memento object (the save's own storage) 4

**Light::TargetComponent**: presentation 1

**Light::VActor::?$SimpleActorFactory**: presentation 1

**Lighting::Director**: presentation 9

**LocationComponent**: image pointer (vftable or static: lifecycle) 1

**Match::Director**: lifecycle (written only by constructors/destructors) 8, image pointer (vftable or static: lifecycle) 2, registry 5, covered 21
covered words: 21 in 15 ranges (E E7, memento)

**Match::Director::Memento**: memento object (the save's own storage) 1

**Match::FinishMessage**: image pointer (vftable or static: lifecycle) 1

**Match::FirstAttackMessage**: image pointer (vftable or static: lifecycle) 1

**Match::ResultMessage**: image pointer (vftable or static: lifecycle) 1

**Match::RoundTimeMessage**: image pointer (vftable or static: lifecycle) 1

**Match::SetupMessage**: image pointer (vftable or static: lifecycle) 1

**Match::StandOffTimeMessage**: image pointer (vftable or static: lifecycle) 1

**PauseMessage**: image pointer (vftable or static: lifecycle) 1

**Projectile::Actor**: lifecycle (written only by constructors/destructors) 8, image pointer (vftable or static: lifecycle) 2

**Projectile::ActorFactory**: lifecycle (written only by constructors/destructors) 1, image pointer (vftable or static: lifecycle) 1

**Projectile::CoordinatorFactory**: image pointer (vftable or static: lifecycle) 1

**Projectile::Detail::ActionComponent**: lifecycle (written only by constructors/destructors) 2, image pointer (vftable or static: lifecycle) 5, covered 34
covered words: 34 in 27 ranges (memento)

**Projectile::Detail::Actor**: MISSING 1, lifecycle (written only by constructors/destructors) 4, image pointer (vftable or static: lifecycle) 2, actor header 4, registry 5, covered 30
covered words: 30 in 11 ranges (E E4, memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x114 | sub_498860 | no |  | - | MISSING | sub_498860, sub_B54A40 +1 |

**Projectile::Detail::Actor::Memento**: memento object (the save's own storage) 1

**Projectile::Detail::AliveState**: image pointer (vftable or static: lifecycle) 1

**Projectile::Detail::BornState**: image pointer (vftable or static: lifecycle) 1

**Projectile::Detail::Coordinator**: MISSING 9, unknown (no reader found) 4, lifecycle (written only by constructors/destructors) 5, image pointer (vftable or static: lifecycle) 2, actor header 9, outside the class (context mixing) 50, registry 5, covered 3
covered words: 3 in 3 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x58 | sub_47E450, sub_4980A0 | no |  | - | MISSING | Projectile::Detail::Coordinator::vf3, sub_4980A0 +1 |
| +0x5C | Projectile::Detail::Coordinator::vf3, sub_485890 +1 | no |  | - | MISSING | Projectile::Detail::Coordinator::vf3, sub_4980A0 +1 |
| +0x60 | sub_47E450, sub_4980A0 | no |  | - | MISSING | Projectile::Detail::AliveState::vf6, sub_485890 |
| +0xF0..+0x100 | sub_886D30 | no |  | - | MISSING | Projectile::Detail::SuspendState::vf6, sub_885C20 +1 |
| +0x124 | sub_B54F70 | no |  | - | unknown (no reader found) |  |
| +0x130 | Chara::Detail::RingInState::vf16 | no |  | - | MISSING | Chara::Detail::RingOutState::vf16 |
| +0x134 | Chara::Detail::RingInState::vf16 | no |  | - | unknown (no reader found) |  |
| +0x138 | Chara::Detail::RingInState::vf16 | no |  | - | MISSING | Chara::Detail::AssaultState::vf16 |
| +0x13C | Chara::Detail::RingInState::vf16 | no |  | - | unknown (no reader found) |  |
| +0x170 | Chara::Detail::ForwardState::vf16 | no |  | - | unknown (no reader found) |  |

**Projectile::Detail::Coordinator::Memento**: memento object (the save's own storage) 4

**Projectile::Detail::DeadState**: image pointer (vftable or static: lifecycle) 1

**Projectile::Detail::LocationComponent**: image pointer (vftable or static: lifecycle) 1

**Projectile::Detail::Manager**: MISSING 6, unknown (no reader found) 4, lifecycle (written only by constructors/destructors) 5, image pointer (vftable or static: lifecycle) 2, actor header 9, outside the class (context mixing) 50, registry 5, covered 4
covered words: 4 in 3 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0xF0..+0x100 | sub_886D30 | no |  | - | MISSING | Projectile::Detail::SuspendState::vf6, sub_885C20 +1 |
| +0x124 | sub_B54F70 | no |  | - | unknown (no reader found) |  |
| +0x130 | Chara::Detail::RingInState::vf16 | no |  | - | MISSING | Chara::Detail::RingOutState::vf16 |
| +0x134 | Chara::Detail::RingInState::vf16 | no |  | - | unknown (no reader found) |  |
| +0x138 | Chara::Detail::RingInState::vf16 | no |  | - | MISSING | Chara::Detail::AssaultState::vf16 |
| +0x13C | Chara::Detail::RingInState::vf16 | no |  | - | unknown (no reader found) |  |
| +0x170 | Chara::Detail::ForwardState::vf16 | no |  | - | unknown (no reader found) |  |

**Projectile::Detail::Manager::Memento**: memento object (the save's own storage) 2

**Projectile::Detail::StateMachine**: image pointer (vftable or static: lifecycle) 1

**Projectile::Detail::SuspendState**: image pointer (vftable or static: lifecycle) 1

**Projectile::Detail::VFXTargetComponent**: presentation 1

**Projectile::Detail::VisualComponent**: presentation 5

**Projectile::Detail::VisualComponent::Memento**: memento object (the save's own storage) 1

**Projectile::ManagerFactory**: lifecycle (written only by constructors/destructors) 1, image pointer (vftable or static: lifecycle) 1

**Rank::Director**: lifecycle (written only by constructors/destructors) 8, image pointer (vftable or static: lifecycle) 2, registry 5

**Rank::Director::Memento**: memento object (the save's own storage) 1

**RenderPass::Actor**: presentation 15

**RenderPass::ActorFactory**: presentation 1

**Replay::Director**: lifecycle (written only by constructors/destructors) 8, image pointer (vftable or static: lifecycle) 2, registry 5, covered 1
covered words: 1 in 1 ranges (memento)

**Replay::Director::Memento**: memento object (the save's own storage) 1

**ReplayIO**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 299

**Request**: image pointer (vftable or static: lifecycle) 1

**RequestStrategy**: image pointer (vftable or static: lifecycle) 1

**Scene**: lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 1

**SceneMessage**: lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 1

**Screen::Actor**: presentation 14

**Screen::ActorFactory**: presentation 5

**Screen::FadeVisualComponent**: presentation 1

**SecondaryComponent**: lifecycle (written only by constructors/destructors) 6, image pointer (vftable or static: lifecycle) 1

**SecondaryForceComponent**: lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 1

**Sound::ActorFactory**: presentation 2

**Sound::ControlComponent**: presentation 1

**Sound::CueSheetComponent**: presentation 4

**Sound::CueSheetComponentFactory**: presentation 1

**Sound::Detail::Actor**: presentation 45

**Sound::Detail::ActorFactory::CueSheetComponentFactory**: presentation 9

**Sound::Detail::Player**: presentation 2

**SystemFactory**: lifecycle (written only by constructors/destructors) 9, image pointer (vftable or static: lifecycle) 1

**SystemMessage**: lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 1

**SystemOperator**: unknown (no reader found) 1, image pointer (vftable or static: lifecycle) 1

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x0 | ISystemOperator::vf9 | no |  | - | unknown (no reader found) |  |

**Team::ActorFactory**: image pointer (vftable or static: lifecycle) 1

**Team::Detail::Actor**: MISSING 6, unknown (no reader found) 4, lifecycle (written only by constructors/destructors) 3, image pointer (vftable or static: lifecycle) 2, actor header 10, outside the class (context mixing) 50, registry 5, covered 3
covered words: 3 in 3 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0xF0..+0x100 | sub_886D30 | no |  | - | MISSING | Projectile::Detail::SuspendState::vf6, sub_885C20 +1 |
| +0x124 | sub_B54F70 | no |  | - | unknown (no reader found) |  |
| +0x130 | Chara::Detail::RingInState::vf16 | no |  | - | MISSING | Chara::Detail::RingOutState::vf16 |
| +0x134 | Chara::Detail::RingInState::vf16 | no |  | - | unknown (no reader found) |  |
| +0x138 | Chara::Detail::RingInState::vf16 | no |  | - | MISSING | Chara::Detail::AssaultState::vf16 |
| +0x13C | Chara::Detail::RingInState::vf16 | no |  | - | unknown (no reader found) |  |
| +0x170 | Chara::Detail::ForwardState::vf16 | no |  | - | unknown (no reader found) |  |

**Team::Detail::Actor::Memento**: memento object (the save's own storage) 1

**Team::Detail::StatusComponent**: image pointer (vftable or static: lifecycle) 2, covered 17
covered words: 17 in 15 ranges (memento)

**Team::Detail::StatusComponent::Memento**: memento object (the save's own storage) 4

**Team::StatusComponent**: image pointer (vftable or static: lifecycle) 1

**Time::Director**: lifecycle (written only by constructors/destructors) 8, image pointer (vftable or static: lifecycle) 2, registry 5

**Time::Director::Memento**: memento object (the save's own storage) 1

**Training::Director**: MISSING 4, unknown (no reader found) 5, lifecycle (written only by constructors/destructors) 10, image pointer (vftable or static: lifecycle) 2, registry 5, covered 1
covered words: 1 in 1 ranges (memento)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0xAC..+0xB4 | sub_4EF7C0 | no |  | - | MISSING | sub_4EF700, sub_BB5440 |
| +0xB4 | sub_BB5440 | no |  | - | MISSING | sub_4EF700 |
| +0xB8 | sub_4EF700, sub_BB5440 | no |  | - | MISSING | sub_BB5440 |
| +0x118 | Training::Director::vf3 | no |  | - | unknown (no reader found) |  |
| +0x120..+0x12C | Training::Director::vf3 | no |  | - | unknown (no reader found) |  |
| +0x148 | Training::Director::vf3 | no |  | - | unknown (no reader found) |  |

**Training::Director::Memento**: memento object (the save's own storage) 1

**Vfx::ActorFactory**: presentation 2

**Vfx::CoordinatorFactory**: presentation 1

**Vfx::Impl::Actor**: presentation 10, registry 5, covered 4
covered words: 4 in 1 ranges (memento)

**Vfx::Impl::Actor::Memento**: memento object (the save's own storage) 1

**Vfx::Impl::Container**: presentation 40, outside the class (context mixing) 50, registry 5

**Vfx::Impl::Container::Memento**: memento object (the save's own storage) 1

**Vfx::Impl::Coordinator**: presentation 78

**Vfx::Impl::LocationComponent**: presentation 1

**Vfx::Impl::Manager**: presentation 15

**Vfx::Impl::ObjectLocationComponent**: presentation 1

**Vfx::Impl::ObjectTargetComponent**: presentation 1

**Vfx::Impl::ObjectVisualComponent**: presentation 53

**Vfx::Impl::ObjectVisualComponent::Memento**: memento object (the save's own storage) 1

**Vfx::Impl::ParticleVisualComponent**: presentation 55

**Vfx::Impl::SettingComponent**: presentation 1

**Vfx::Impl::SettingComponent::Memento**: memento object (the save's own storage) 1

**Vfx::Impl::SignalComponent**: presentation 4

**Vfx::Impl::TraceVisualComponent**: presentation 55

**Vfx::ManagerFactory**: presentation 2

**Vfx::PostEffectActor**: presentation 27, outside the class (context mixing) 51, registry 5, covered 1
covered words: 1 in 1 ranges (memento)

**Vfx::PostEffectActor::Memento**: memento object (the save's own storage) 1

**Vfx::PostEffectActorFactory**: presentation 1

**Vfx::PostEffectAnimationComponent**: presentation 3

**Vfx::PostEffectAnimationComponent::Memento**: memento object (the save's own storage) 2

**Vfx::TargetComponent**: presentation 1

**Vfx::VisualComponent**: presentation 49

**Vfx::VisualComponent::Memento**: memento object (the save's own storage) 1

**View::Director**: presentation 10, registry 5, covered 33
covered words: 33 in 2 ranges (memento)

**View::Director::Memento**: memento object (the save's own storage) 1

**VisualComponent**: presentation 1

**Action::Component->+0x2A0**: covered 20
covered words: 20 in 4 ranges (memento)

**Action::Component->+0x3F8**: covered 3
covered words: 3 in 2 ranges (memento)

**Action::Component->+0x94**: covered 21
covered words: 21 in 4 ranges (memento)

**Chara::Detail::ActionComponent->+0x2A0**: covered 20
covered words: 20 in 4 ranges (memento)

**Chara::Detail::ActionComponent->+0x3F8**: covered 3
covered words: 3 in 2 ranges (memento)

**Chara::Detail::ActionComponent->+0x584**: covered 2
covered words: 2 in 2 ranges (memento)

**Chara::Detail::ActionComponent->+0x58C**: covered 2
covered words: 2 in 1 ranges (memento)

**Chara::Detail::ActionComponent->+0x94**: covered 21
covered words: 21 in 4 ranges (memento)

**Chara::Detail::Actor->+0x3690**: covered 6
covered words: 6 in 5 ranges (memento)

**Chara::Detail::Coordinator->+0x68**: covered 2
covered words: 2 in 1 ranges (memento)

**Chara::Detail::Coordinator->+0x6C**: covered 2
covered words: 2 in 1 ranges (memento)

**Chara::Detail::Coordinator->+0x78**: covered 2
covered words: 2 in 1 ranges (memento)

**Chara::Detail::Coordinator->+0x7C**: covered 2
covered words: 2 in 1 ranges (memento)

**Chara::Detail::GemControlComponent->+0x188**: covered 2
covered words: 2 in 2 ranges (memento)

**Chara::Detail::GemControlComponent->+0x194**: covered 2
covered words: 2 in 2 ranges (memento)

**Chara::Detail::GemControlComponent::Memento->+0x130**: memento object (the save's own storage) 2

**Chara::Detail::GemControlComponent::Memento->+0x13C**: memento object (the save's own storage) 2

**ColorFadeComponent->+0x18**: covered 1
covered words: 1 in 1 ranges (memento)

**ColorFadeComponent::Memento->+0x4**: memento object (the save's own storage) 2

**Detail::System->+0x24**: covered 4
covered words: 4 in 4 ranges (E E10)

**Detail::System->+0x54**: MISSING 10, covered 2
covered words: 2 in 2 ranges (E E6)

| offset | written by | memento | extra | hashed | verdict | readers |
|---|---|---|---|---|---|---|
| +0x10 | Battle::Detail::System::Update, Detail::DirectorMediator::vf16 +1 | no |  | - | MISSING | Battle::Detail::System::Update |
| +0x1C | Detail::DirectorMediator::vf21 | no |  | - | MISSING | Detail::DirectorMediator::vf25 |
| +0x20..+0x30 | Battle::Detail::System::Update | no |  | - | MISSING | Battle::Detail::System::Update, Detail::DirectorMediator::vf29 +1 |
| +0x30..+0x38 | Battle::Detail::System::Update, Detail::System::vf1 | no |  | - | MISSING | Battle::Detail::System::Update, Detail::System::vf4 |
| +0x38 | Detail::DirectorMediator::vf36 | no |  | - | MISSING | Battle::Detail::System::Update, Detail::DirectorMediator::vf37 |
| +0x3C | Detail::DirectorMediator::vf38 | no |  | - | MISSING | Detail::DirectorMediator::vf39, Detail::System::vf4 |

**Projectile::Detail::ActionComponent->+0x2A0**: covered 20
covered words: 20 in 4 ranges (memento)

**Projectile::Detail::ActionComponent->+0x3F8**: covered 3
covered words: 3 in 2 ranges (memento)

**Projectile::Detail::ActionComponent->+0x94**: covered 21
covered words: 21 in 4 ranges (memento)

**Projectile::Detail::Coordinator->+0x68**: covered 2
covered words: 2 in 1 ranges (memento)

**Projectile::Detail::Coordinator->+0x6C**: covered 2
covered words: 2 in 1 ranges (memento)

**Projectile::Detail::Manager->+0x88**: covered 2
covered words: 2 in 1 ranges (memento)

**Projectile::Detail::Manager->+0xA8**: covered 2
covered words: 2 in 2 ranges (memento)

**Projectile::Detail::Manager::Memento->+0x28**: memento object (the save's own storage) 2

**ReplayIO->+0x2D4**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 187

**ReplayIO->+0x2D8**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 187

**ReplayIO->+0x2E4**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 19

**ReplayIO->+0x2E8**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 19

**ReplayIO->+0x2F4**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 43

**ReplayIO->+0x2F8**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 43

**ReplayIO->+0x334**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 1

**ReplayIO->+0x354**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 3

**ReplayIO->+0x358**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 3

**ReplayIO->+0x700**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 1

**Vfx::Impl::Actor->+0x58**: covered 1
covered words: 1 in 1 ranges (memento)

**Vfx::Impl::Actor->+0x5C**: covered 1
covered words: 1 in 1 ranges (memento)

**Vfx::PostEffectAnimationComponent::Memento->+0x4**: memento object (the save's own storage) 2

**Chara::Detail::Coordinator->+0x68->+0x4**: covered 2
covered words: 2 in 2 ranges (memento)

**Chara::Detail::Coordinator->+0x6C->+0x4**: covered 1
covered words: 1 in 1 ranges (memento)

**Chara::Detail::Coordinator->+0x78->+0x4**: covered 2
covered words: 2 in 2 ranges (memento)

**Chara::Detail::Coordinator->+0x7C->+0x4**: covered 1
covered words: 1 in 1 ranges (memento)

**Chara::Detail::GemControlComponent->+0x188->+0x0**: covered 1
covered words: 1 in 1 ranges (memento)

**Chara::Detail::GemControlComponent->+0x194->+0x0**: covered 1
covered words: 1 in 1 ranges (memento)

**Projectile::Detail::Coordinator->+0x68->+0x4**: covered 2
covered words: 2 in 2 ranges (memento)

**Projectile::Detail::Coordinator->+0x6C->+0x4**: covered 1
covered words: 1 in 1 ranges (memento)

**ReplayIO->+0x2D4->+0x0**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 1

**ReplayIO->+0x2D4->+0x2E4**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 1

**ReplayIO->+0x2D4->+0x2E8**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 1

**ReplayIO->+0x2D4->+0x2F4**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 1

**ReplayIO->+0x2D4->+0x2F8**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 1

**ReplayIO->+0x2D8->+0x0**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 1

**ReplayIO->+0x2E4->+0x0**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 1

**ReplayIO->+0x2E4->+0x50**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 1

**ReplayIO->+0x2E4->+0x54**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 1

**ReplayIO->+0x2E8->+0x0**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 1

**ReplayIO->+0x2F4->+0x5C**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 4

**ReplayIO->+0x2F4->+0x60**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 4

**ReplayIO->+0x354->+0x0**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 1

**ReplayIO->+0x358->+0x0**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 1

**ReplayIO->+0x2F4->+0x5C->+0x4**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 4

**ReplayIO->+0x2F4->+0x5C->+0x8**: excluded (E11: the replay recorder, idle offline, asserted at Bind) 4

Pointees of unknown class (words written through a pointer field the alias table does not name; mostly std containers, shared_ptr control blocks and component tables), by the class holding the pointer: Chara::Detail::Actor 295302, Vfx::Impl::ParticleVisualComponent 98447, Vfx::Impl::Container 98412, AI::Detail::Actor 98405, Team::Detail::Actor 98398, Chara::Detail::Coordinator 98395, Light::Actor 98395, Vfx::PostEffectActor 98395, Projectile::Detail::Coordinator 98394, Vfx::Impl::Coordinator 98394, Projectile::Detail::Manager 98391, Chara::Detail::ALS::UniqueControlComponent 65716, Chara::Detail::ActionComponent 65571, Decor::MotionComponent 32878, Input::Director 32863, Chara::Detail::GUL::UniqueControlComponent 32859, Chara::Detail::JRI::UniqueControlComponent 32859, Chara::Detail::OGR::UniqueControlComponent 32859, Chara::Detail::PSN::UniqueControlComponent 32859, Chara::Detail::RAV::UniqueControlComponent 32859, Chara::Detail::RLN::UniqueControlComponent 32859, Chara::Detail::UniqueControlComponent 32859, Chara::Detail::YOS::UniqueControlComponent 32859, Vfx::Impl::VisualResource 32810, Projectile::Detail::VisualResource 32802, Command::Resource 32800, Action::Resource 32794, Field::Detail::Resource 32790, Detail::System 259, Detail::DirectorMediator 219, Decor::RemixComponent 110, Field::Detail::Actor 106, Decor::ModelComponent 91, Chara::ActorFactory 90, Camera::Detail::Actor 89, Vfx::Impl::Actor 71, Detail::ActorMediator 40, Sound::Detail::Actor 38, Projectile::Detail::Actor 35, ItemActor_BLR_Mask 32, Vfx::Impl::TraceVisualComponent 32, Chara::Detail::SoundCueSheetComponentFactory 28, View::Director 25, ItemActor_BLR_Claw 22, ItemActor_CDY_Knife 22, RenderPass::Actor 22, Chara::Detail::VisualComponent 20, Decor::Detail::Actor 20, Decor::VisualComponent 18, DecorFx::Detail::Actor 18, Chara::Detail::Gadget 17, Decor::MaterialMotionComponent 16, Sound::Detail::ActorFactory::CueSheetComponentFactory 16, Detail::JobManager 15, ItemActor 15, SystemFactory 15, Projectile::ActorFactory 13, Vfx::Impl::Manager 13, ItemCoordinator::Factory 12, Light::SourceComponent 12, Vfx::ActorFactory 12, Decor::Behavior 11, Screen::Actor 11, Vfx::Impl::SettingComponent 11, Decor::ReactionComponent 9, DecorFx::ParticleComponent 9, ItemActor_CDY_Knife::Factory 9, DecorFx::VisualComponent 8, Vfx::Impl::ObjectVisualComponent 8, Action::Component 7, Analysis::Director 7, Field::Detail::SoundComponent 7, Lighting::Director 7, Vfx::PostEffectAnimationComponent 7, Request 6, Training::Director 6, Action::Actor 5, Actor 5, BlackOut::Director 5, Chara::Actor 5, Chara::Detail::CommandComponent 5, Decor::LightTargetComponent 5, Director 5, Field::AmbientSoundComponent 5, ItemCoordinator 5, Match::Director 5, Projectile::Actor 5, Rank::Director 5, Replay::Director 5, Time::Director 5, Action::SoundCueSheetComponentFactory 4, Actor 4, Chara::Detail::StatusComponent 4, ColorFadeComponent 4, Decor::CollisionComponent 4, Detail::TaskManager 4, Projectile::Detail::ActionComponent 4, Projectile::Detail::VisualComponent 4, SecondaryComponent 4, SecondaryForceComponent 4, Action::SoundControlComponent 3, Chara::AttackMessage 3, Chara::Detail::SoundControlComponent 3, Field::ActorFactory 3, ItemActor_BLR_Claw::Factory 3, ItemActor_BLR_Mask::Factory 3, Light::TargetComponent 3, Sound::ControlComponent 3, Vfx::VisualComponent 3, Action::BodyHolder 2, Action::Component 2, Action::EventMessage 2, ActorComponent 2, Chara::Detail::BLR::UniqueControlComponent 2, Chara::Detail::CDY::UniqueControlComponent 2, Chara::Detail::GadgetComponent 2, Chara::Detail::GemControlComponent 2, Chara::Detail::GroundTouchControlComponent 2, Chara::Detail::HEI::UniqueControlComponent 2, Chara::Detail::LocationComponent 2, Chara::Detail::SightControlComponent 2, Chara::Detail::VFXTargetComponent 2, Chara::StatusComponent 2, Command::Component 2, Command::Detail::Controller 2, EventBrushComponent 2, Input::Detail::Director 2, LocationComponent 2, Projectile::Detail::LocationComponent 2, Projectile::Detail::VFXTargetComponent 2, Screen::FadeVisualComponent 2, Sound::CueSheetComponent 2, Sound::Detail::Player 2, Team::Detail::StatusComponent 2, Team::StatusComponent 2, Vfx::Impl::LocationComponent 2, Vfx::Impl::ObjectLocationComponent 2, Vfx::Impl::ObjectTargetComponent 2, Vfx::Impl::SignalComponent 2, Vfx::TargetComponent 2, VisualComponent 2, Action::Action::BAC::UBODY::V?$RectangleData::?$DataHolder 1, Action::Action::VAttackData::?$DataHolder 1, Action::Action::VHitData::?$DataHolder 1, Action::AttackHolder 1, Action::HitHolder 1, Chara::Detail::CommandSequencer 1, Chara::GemMessage 1, Chara::Message 1, Chara::SkillMessage 1, Chara::TriggerMessage 1, Flow::Common::Fade 1, Flow::Common::Reset 1, Flow::Common::Stop 1, Flow::Common::Wait 1, Flow::Main::Continue 1, Flow::Main::Fight 1, Flow::Main::Finish 1, Flow::Main::FloorChangeDemo 1, Flow::Main::GameOver 1, Flow::Main::IntroDemo 1, Flow::Main::MatchDrawDemo 1, Flow::Main::MatchOver 1, Flow::Main::MatchRestart 1, Flow::Main::MatchResultDemo 1, Flow::Main::MatchStart 1, Flow::Main::OutroDemo 1, Flow::Main::Ready 1, Flow::Main::RoundDoubleKODemo 1, Flow::Main::RoundOver 1, Flow::Main::RoundRestart 1, Flow::Main::RoundResultDemo 1, Flow::Main::RoundStart 1, ISystemOperator 1, Scene 1, SystemOperator 1, Vfx::ManagerFactory 1.

### (b) Globals the update writes

Every write the update makes to an address in .data/.bss (directly, or through a callee that was handed the address). 1098 words. Verdicts: covered elsewhere (a module owns it), init-once guard (only `|= bit`), write-only in the update, read and written in the same functions only, read by another function.

Counts: write-only in the update 716, read by another function 192, read and written in the same functions only 122, init-once guard (|= bit, never cleared in the update) 60, covered elsewhere 8.
Rows: the globals read by another function; the rest are counted (all are in state_coverage.json).


| global | written by | read by (others) | verdict |
|---|---|---|---|
| 0xF3B418 | sub_6189A9 | sub_61996F | read by another function |
| 0xF828D4 | sub_7929A0 | GameMementoKey::ClearKey, sub_40CE90 +3 | read by another function |
| 0xF829BC | sub_7929A0 | GameMementoKey::ClearKey, sub_40CE90 +3 | read by another function |
| 0xFBB794 | sub_5EEC18, sub_5EED80 | sub_5EEC0B, sub_5EED00 | read by another function |
| 0xFBB7CC | sub_5F0F76 | sub_5F1730, sub_5F18E8 +1 | read by another function |
| 0xFC456C | sub_61996F, sub_619A40 | sub_6189C4, sub_6189F5 | read by another function |
| 0x11C7834 | sub_7929A0 | GameMementoKey::ClearKey, sub_4011A0 +3 | read by another function |
| 0x11CC1E4 | sub_471F60 | sub_BC0900 | read by another function |
| 0x11CF064 | sub_540B80 | sub_57E6B0 | read by another function |
| 0x11CF094 | sub_5484C0 | sub_504030, sub_7A05C0 +4 | read by another function |
| 0x11CFFA0 | EmTraceEngine_GlobalCtor | Vfx::Impl::TraceVisualComponent::vf15, Vfx::Impl::TraceVisualComponent::vf16 +3 | read by another function |
| 0x11D03D8 | sub_783DD0 | sub_784200 | read by another function |
| 0x11D044C | sub_783DD0 | sub_770C90 | read by another function |
| 0x11D06F8 | sub_56C750, sub_57AC80 +1 | Camera::Detail::Actor::vf1 | read by another function |
| 0x11D0DE0 | sub_56C6C0 | sub_56C750, sub_8A22D0 | read by another function |
| 0x11D1060 | sub_7A53F0 | sub_BD8EE0 | read by another function |
| 0x11D1080 | sub_7A53F0 | sub_7A4EF0, sub_BD8B10 | read by another function |
| 0x11D1090 | sub_7A53F0 | sub_7A4EF0 | read by another function |
| 0x11D10A0 | sub_7A53F0 | sub_7A4EF0 | read by another function |
| 0x11D10AC | sub_7A53F0 | sub_BD8B10 | read by another function |
| 0x11D10BC | sub_7A5F10 | sub_B93600, sub_B93670 | read by another function |
| 0x12F1AB4 | sub_5896F0 | sub_76A900, sub_76AE30 +2 | read by another function |
| 0x12F1AE0 | sub_76BBB0, sub_AF76F0 | sub_76D7A0 | read by another function |
| 0x1305AE4 | sub_76BBB0, sub_AF76F0 | sub_588D50 | read by another function |
| 0x1305AEC | sub_76BBB0, sub_AF76F0 | sub_76BFB0, sub_76CAF0 | read by another function |
| 0x1305B18 | sub_76BCE0, sub_AF76F0 | sub_76D7A0 | read by another function |
| 0x1311B1C | sub_76BCE0, sub_AF76F0 | sub_588B60 | read by another function |
| 0x1311B24 | sub_76BCE0, sub_AF76F0 | sub_76C020, sub_76CC40 | read by another function |
| 0x1323B94 | sub_585680 | sub_781FF0 | read by another function |
| 0x1324AA0 | sub_585680 | sub_585940 | read by another function |
| 0x1331A88 | sub_7929A0 | GameMementoKey::ClearKey, sub_4011A0 +3 | read by another function |
| 0x1331AA8 | sub_7929A0 | sub_792720, sub_792810 +1 | read by another function |
| 0x1331AAC | sub_7929A0 | sub_7926A0, sub_792720 +1 | read by another function |
| 0x1331AB0 | sub_7929A0 | sub_792720, sub_792810 +1 | read by another function |
| 0x1331AB4 | sub_7929A0 | sub_792720, sub_792810 | read by another function |
| 0x1331AB8 | sub_7929A0 | sub_792810 | read by another function |
| 0x1331ABC | sub_7929A0 | sub_792810 | read by another function |
| 0x1331AD0 | sub_792570, sub_7926A0 +1 | sub_792720, sub_AF76F0 | read by another function |
| 0x1331AD8 | sub_7929A0 | sub_792720, sub_AF76F0 | read by another function |
| 0x13322F8 | sub_589000 | sub_76C080 | read by another function |
| 0x1332330 | sub_588EC0 | sub_76C100 | read by another function |
| 0x1334500 | sub_78C2D0 | sub_78B4A0, sub_78C930 +1 | read by another function |
| 0x1334504 | sub_78C2D0 | sub_78B3C0, sub_78B4A0 +2 | read by another function |
| 0x133450C | sub_78C2D0 | sub_78BED0 | read by another function |
| 0x13347CC | Field::Detail::Resource::vf0, sub_897B50 | sub_452F00 | read by another function |
| 0x1334AB0 | sub_795910 | sub_404080 | read by another function |
| 0x1334AC4 | sub_795910 | sub_404080 | read by another function |
| 0x1334B20 | sub_795910 | sub_404080 | read by another function |
| 0x1334B34 | sub_795910 | sub_404080 | read by another function |
| 0x1334B90 | sub_795910 | sub_404080 | read by another function |
| 0x1334BA4 | sub_795910 | sub_404080 | read by another function |
| 0x1334D8C | sub_403C30 | Chara::Detail::YOS::UniqueControlComponent::vf1_0 | read by another function |
| 0x1334D94 | sub_403C30 | Chara::Detail::RLN::UniqueControlComponent::vf1_0 | read by another function |
| 0x1334D9C | sub_403C30 | Chara::Detail::RAV::UniqueControlComponent::vf1_0 | read by another function |
| 0x1334DA4 | sub_403C30 | Chara::Detail::PSN::UniqueControlComponent::vf1_0 | read by another function |
| 0x1334DAC | sub_403C30 | Chara::Detail::OGR::UniqueControlComponent::vf1_0 | read by another function |
| 0x1334DB4 | sub_403C30 | Chara::Detail::JRI::UniqueControlComponent::vf1_0 | read by another function |
| 0x1334DBC | sub_403C30 | Chara::Detail::HEI::UniqueControlComponent::vf1_0 | read by another function |
| 0x1334DC4 | sub_403C30 | Chara::Detail::GUL::UniqueControlComponent::vf1_0 | read by another function |
| 0x1334DCC | sub_403C30 | Chara::Detail::CDY::UniqueControlComponent::vf1_0 | read by another function |
| 0x1334DD4 | sub_403C30 | Chara::Detail::BLR::UniqueControlComponent::vf1_0 | read by another function |
| 0x1334DDC | sub_403C30 | Chara::Detail::ALS::UniqueControlComponent::vf1_0 | read by another function |
| 0x1334FB0 | sub_770110, sub_770620 +1 | sub_7949E0 | read by another function |
| 0x1334FD0 | Vfx::Impl::ObjectLocationComponent::vf4, sub_4F3FE0 +1 | Chara::Detail::Actor::vf2, Chara::Detail::Coordinator::vf2 +4 | read by another function |
| 0x1334FD4 | sub_485890, sub_49A630 +4 | sub_4998D0 | read by another function |
| 0x1334FD8 | Chara::Detail::CommandSequencer::vf1, sub_49A740 | sub_485890 | read by another function |
| 0x1334FE0 | Chara::Detail::CommandSequencer::vf1, sub_446930 +1 | Chara::Detail::Actor::vf2, Chara::Detail::Coordinator::vf2 +4 | read by another function |
| 0x1334FE4 | Chara::Detail::CommandSequencer::vf1, sub_4EDDC0 | ReplayIO::vf1 | read by another function |
| 0x1334FE8 | Chara::Detail::CommandSequencer::vf1, sub_446930 | Action::HitHolder::vf4 | read by another function |
| 0x1334FFC | sub_4FCEB0 | sub_45D9B0 | read by another function |
| 0x1335020 | sub_44C120, sub_82BDE0 | sub_452F00, sub_78A500 +2 | read by another function |
| 0x1335030 | sub_44C120 | sub_44C170, sub_89B3E0 | read by another function |
| 0x1335040 | sub_44C120 | sub_44C170, sub_89B3E0 | read by another function |
| 0x1335050 | sub_44C120 | sub_44C170, sub_89B3E0 | read by another function |
| 0x1335060 | Chara::Detail::SkillState::vf15, sub_446930 +2 | sub_44C170, sub_89B3E0 | read by another function |
| 0x1335070 | sub_446930 | sub_44C170, sub_89B3E0 | read by another function |
| 0x1335080 | sub_446930 | sub_44C170, sub_89B3E0 | read by another function |
| 0x1335088 | sub_446930, sub_791970 | sub_584910 | read by another function |
| 0x1335090 | sub_446930 | sub_44C170, sub_89B3E0 | read by another function |
| 0x1335098 | sub_446930, sub_791970 | sub_584910 | read by another function |
| 0x13350A0 | sub_446930, sub_584480 | sub_78FA60 | read by another function |
| 0x13350E0 | sub_791970 | sub_8868E0 | read by another function |
| 0x1335160 | sub_791970 | sub_82BDE0 | read by another function |
| 0x13351A0 | sub_791970 | sub_82BDE0 | read by another function |
| 0x1335260 | sub_44C120, sub_49A630 +1 | sub_770110, sub_B172B0 +2 | read by another function |
| 0x13352A0 | Chara::Detail::Coordinator::vf2, Projectile::Detail::Coordinator::vf2 +2 | sub_5842F0 | read by another function |
| 0x13352B0 | Chara::Detail::Coordinator::vf2, Projectile::Detail::Coordinator::vf2 +2 | sub_5842F0 | read by another function |
| 0x13352C0 | Chara::Detail::Coordinator::vf2, Projectile::Detail::Coordinator::vf2 +2 | sub_5842F0 | read by another function |
| 0x13352D0 | sub_44C120 | sub_584030 | read by another function |
| 0x13352E0 | sub_44C120 | sub_5841D0 | read by another function |
| 0x13352F0 | sub_44C120 | sub_5842F0 | read by another function |
| 0x1335330 | sub_791970 | sub_85EDF0 | read by another function |
| 0x1335334 | sub_791970 | sub_85EDF0 | read by another function |
| 0x1335340 | sub_44C120, sub_49A630 | sub_85EDF0 | read by another function |
| 0x1335600 | Chara::Detail::Coordinator::vf2, sub_791970 | sub_5724E0 | read by another function |
| 0x1335630 | Chara::Detail::VisualComponent::vf4, Projectile::Detail::VisualComponent::vf4 +3 | sub_791560 | read by another function |
| 0x1335640 | sub_76E1B0, sub_791970 +2 | sub_789BB0 | read by another function |
| 0x133564C | Chara::Detail::VisualComponent::vf4, Projectile::Detail::VisualComponent::vf4 +3 | sub_791560 | read by another function |
| 0x1335650 | sub_791970 | sub_78A500 | read by another function |
| 0x1335654 | Chara::Detail::Actor::vf2, Chara::Detail::Coordinator::vf2 +3 | sub_78A0D0, sub_78A500 | read by another function |
| 0x1335660 | Projectile::Detail::Coordinator::vf2, sub_44C120 +1 | sub_5724E0 | read by another function |
| 0x1335670 | sub_791970, sub_89B3E0 | sub_790740 | read by another function |
| 0x1335674 | sub_791970, sub_89B3E0 | sub_790740 | read by another function |
| 0x1335678 | sub_584480 | sub_78FEE0 | read by another function |
| 0x133567C | sub_584480 | sub_78FEE0 | read by another function |
| 0x1335680 | sub_794830 | Chara::Detail::Coordinator::vf2, sub_583F20 +3 | read by another function |
| 0x1335684 | sub_794830 | sub_583F20 | read by another function |
| 0x13356E0 | sub_791970 | sub_583F20 | read by another function |
| 0x13356F0 | sub_791970 | sub_583F20 | read by another function |
| 0x1335700 | sub_791970 | sub_583F20 | read by another function |
| 0x13357A0 | Chara::Detail::Coordinator::vf2, Projectile::Detail::Coordinator::vf2 +4 | ItemCoordinator::vf2, Light::Actor::vf2 +4 | read by another function |
| 0x13357A4 | Chara::Detail::Coordinator::vf2, Projectile::Detail::Coordinator::vf2 +4 | sub_78A500 | read by another function |
| 0x13357B0 | Chara::Detail::Coordinator::vf2, ItemCoordinator::vf2 +1 | sub_78A500 | read by another function |
| 0x13357B4 | Chara::Detail::Coordinator::vf2, ItemCoordinator::vf2 +1 | sub_78A500 | read by another function |
| 0x13357C0 | Chara::Detail::Coordinator::vf2, ItemCoordinator::vf2 +1 | sub_78A500 | read by another function |
| 0x13357C4 | Chara::Detail::Coordinator::vf2, ItemCoordinator::vf2 +1 | sub_78A500 | read by another function |
| 0x13357D0 | Projectile::Detail::Coordinator::vf2, sub_792C50 | sub_78A500 | read by another function |
| 0x13357D4 | sub_792C50 | sub_78A500 | read by another function |
| 0x13357E0 | sub_78A0D0, sub_792C50 | sub_78A500 | read by another function |
| 0x13357E4 | sub_78A0D0, sub_792C50 | sub_78A500 | read by another function |
| 0x13357F0 | sub_792C50 | sub_78A500 | read by another function |
| 0x13357F4 | sub_792C50 | sub_78A500 | read by another function |
| 0x1335820 | sub_792C50 | sub_78A500 | read by another function |
| 0x1335824 | Chara::Detail::Coordinator::vf2, Light::Actor::vf2 +9 | sub_78A500, sub_792C00 +3 | read by another function |
| 0x1335828 | Chara::Detail::Coordinator::vf2, ItemCoordinator::vf2 +10 | sub_792C00, sub_793CE0 +2 | read by another function |
| 0x133582C | Chara::Detail::Coordinator::vf2, Light::Actor::vf2 +9 | sub_789E70, sub_792C00 +3 | read by another function |
| 0x1335830 | Chara::Detail::Coordinator::vf2, Light::Actor::vf2 +9 | sub_789E70, sub_78A500 +4 | read by another function |
| 0x1335834 | sub_794620 | sub_78A500 | read by another function |
| 0x1335844 | sub_794620 | Chara::Detail::Coordinator::vf2, Projectile::Detail::Coordinator::vf2 +2 | read by another function |
| 0x13358CC | sub_794620 | sub_789E70 | read by another function |
| 0x13358D0 | sub_794620 | sub_789E70 | read by another function |
| 0x13358D4 | sub_794620 | sub_789E70 | read by another function |
| 0x13358D8 | sub_794620 | sub_789E70 | read by another function |
| 0x13358DC | sub_794620 | sub_789E70 | read by another function |
| 0x13358E4 | sub_794620 | sub_793360 | read by another function |
| 0x13358E8 | sub_794620 | sub_793360 | read by another function |
| 0x13358EC | sub_794420 | sub_583CC0 | read by another function |
| 0x13358F0 | sub_794420 | sub_583CC0 | read by another function |
| 0x13358F4 | sub_794420 | sub_583CC0 | read by another function |
| 0x13358F8 | sub_794420 | sub_583CC0 | read by another function |
| 0x13358FC | sub_794420 | sub_583CC0 | read by another function |
| 0x1335900 | sub_794420 | sub_583CC0 | read by another function |
| 0x133591C | sub_794420 | sub_583CC0 | read by another function |
| 0x1335920 | sub_794420 | sub_583CC0 | read by another function |
| 0x1335924 | sub_794420 | sub_583CC0 | read by another function |
| 0x1335928 | sub_794420 | sub_583CC0 | read by another function |
| 0x133592C | sub_794420 | sub_583CC0 | read by another function |
| 0x1335930 | sub_794420 | sub_583CC0 | read by another function |
| 0x133594C | sub_794420 | sub_583CC0 | read by another function |
| 0x1335950 | sub_794420 | sub_583CC0 | read by another function |
| 0x1335954 | sub_794420 | sub_583CC0 | read by another function |
| 0x1335958 | sub_794420 | sub_583CC0 | read by another function |
| 0x133595C | sub_794420 | sub_583CC0 | read by another function |
| 0x1335960 | sub_794420 | sub_583CC0 | read by another function |
| 0x133597C | sub_794420 | sub_583CC0 | read by another function |
| 0x1335980 | sub_794420 | sub_583CC0 | read by another function |
| 0x1335984 | sub_794420 | sub_583CC0 | read by another function |
| 0x1335988 | sub_794420 | sub_583CC0 | read by another function |
| 0x133598C | sub_794420 | sub_583CC0 | read by another function |
| 0x1335990 | sub_794420 | sub_583CC0 | read by another function |
| 0x13359AC | sub_794420 | sub_583CC0 | read by another function |
| 0x13359B0 | sub_794420 | sub_583CC0 | read by another function |
| 0x13359B4 | sub_794420 | sub_583CC0 | read by another function |
| 0x13359B8 | sub_794420 | sub_583CC0 | read by another function |
| 0x13359BC | sub_794420 | sub_583CC0 | read by another function |
| 0x13359C0 | sub_794420 | sub_583CC0 | read by another function |
| 0x13359F0 | sub_794620 | sub_78A500 | read by another function |
| 0x13359F8 | sub_794620 | Chara::Detail::Coordinator::vf2 | read by another function |
| 0x13359FC | sub_794620 | Chara::Detail::Coordinator::vf2, Projectile::Detail::Coordinator::vf2 +4 | read by another function |
| 0x1335A00 | sub_794620 | Chara::Detail::Coordinator::vf2, ItemCoordinator::vf2 +4 | read by another function |
| 0x1335A10 | Chara::Detail::Coordinator::vf2, Chara::Detail::VisualComponent::vf4 +5 | sub_76D7A0, sub_76E1B0 +1 | read by another function |
| 0x1335A14 | Chara::Detail::VisualComponent::vf4, Projectile::Detail::VisualComponent::vf4 +2 | sub_76D7A0, sub_78A500 | read by another function |
| 0x1335A18 | Chara::Detail::VisualComponent::vf4, Projectile::Detail::VisualComponent::vf4 +2 | sub_76D7A0 | read by another function |
| 0x1335A1C | sub_794830 | sub_588670 | read by another function |
| 0x1335A20 | sub_794830 | sub_588670 | read by another function |
| 0x1335A24 | sub_89B3E0, sub_B5ECA0 | sub_585350 | read by another function |
| 0x1335A2C | sub_B5ECA0 | sub_585350 | read by another function |
| 0x1335A34 | sub_89B3E0, sub_B5ECA0 | sub_585350 | read by another function |
| 0x1335A3C | sub_B5ECA0 | sub_585350 | read by another function |
| 0x1335A44 | sub_89B3E0, sub_B5ECA0 | sub_585350 | read by another function |
| 0x1335A50 | sub_446930, sub_89B3E0 | sub_585350 | read by another function |
| 0x1335A90 | sub_794830, sub_B172B0 | sub_76D7A0, sub_78A500 | read by another function |
| 0x1335A94 | sub_76D7A0, sub_794830 | sub_78A500 | read by another function |
| 0x1336AC8 | sub_8D3240 | Chara::Detail::StandState::vf15 | read by another function |
| 0x1336B24 | Chara::Detail::DownState::vf15 | Chara::Detail::StandState::vf15 | read by another function |
| 0x1336B30 | Chara::Detail::DownState::vf15 | sub_8DD620 | read by another function |
| 0x1338680 | sub_885200 | sub_8DD620 | read by another function |
| 0x1338684 | sub_885200 | sub_8DD620 | read by another function |
| 0x13386A8 | Chara::Detail::StandState::vf15 | sub_8C1B00 | read by another function |
| 0x1346C70 | Field::Detail::Resource::vf0 | sub_403E20 | read by another function |
| 0x1346C80 | Field::Detail::Resource::vf0, sub_404080 | sub_48DA30 | read by another function |
| 0x1346C84 | Field::Detail::Resource::vf0 | sub_403E20 | read by another function |

### (c) MISSING, ranked

Written by the update, in no memento and no extra, in a gameplay class, and read back by gameplay code in the update. Ranked by the owner's gameplay weight, then the number of readers.

`x` marks a range every writer of which is a method of another class (context mixing: most likely that class's object, listed last).

| # | owner | range | written by | read by | x |
|---|---|---|---|---|---|
| 1 | Chara::Detail::Coordinator | +0x58 | sub_477D40, sub_47E450 | Chara::Detail::Coordinator::vf2, Chara::Detail::Coordinator::vf3, sub_477D40, sub_484950 +2 |  |
| 2 | Chara::Detail::Coordinator | +0x5C | Chara::Detail::Coordinator::vf3, sub_477D40, sub_485890 | Chara::Detail::Coordinator::vf2, Chara::Detail::Coordinator::vf3, sub_477D40, sub_484950 +2 |  |
| 3 | Chara::Detail::CommandComponent | +0x3C | Chara::Detail::CommandComponent::vf21, sub_8BFDC0, sub_8BFF70 | sub_8BFDC0, sub_8BFF70, sub_B142B0 |  |
| 4 | Chara::Detail::Coordinator | +0xF0..+0x100 | sub_886D30 | Projectile::Detail::SuspendState::vf6, sub_885C20, sub_886D30 |  |
| 5 | Projectile::Detail::Actor | +0x114 | sub_498860 | sub_498860, sub_B54A40, sub_B551E0 |  |
| 6 | Projectile::Detail::Coordinator | +0x58 | sub_47E450, sub_4980A0 | Projectile::Detail::Coordinator::vf3, sub_4980A0, sub_4992F0 |  |
| 7 | Projectile::Detail::Coordinator | +0x5C | Projectile::Detail::Coordinator::vf3, sub_485890, sub_4980A0 | Projectile::Detail::Coordinator::vf3, sub_4980A0, sub_4992F0 |  |
| 8 | Projectile::Detail::Coordinator | +0xF0..+0x100 | sub_886D30 | Projectile::Detail::SuspendState::vf6, sub_885C20, sub_886D30 |  |
| 9 | Projectile::Detail::Manager | +0xF0..+0x100 | sub_886D30 | Projectile::Detail::SuspendState::vf6, sub_885C20, sub_886D30 |  |
| 10 | Chara::Detail::CommandComponent | +0x2C | Chara::Detail::CommandComponent::vf21, sub_8BFDC0, sub_8C2070 | sub_8BFDC0, sub_8C2430 |  |
| 11 | Chara::Detail::CommandComponent | +0x30 | Chara::Detail::CommandComponent::vf21, sub_8C2070 | sub_8C2430, sub_B142B0 |  |
| 12 | Chara::Detail::CommandComponent | +0x34 | Chara::Detail::CommandComponent::vf21, sub_8BFF70, sub_8C2070 | sub_8BFDC0, sub_8BFF70 |  |
| 13 | Chara::Detail::CommandComponent | +0x64 | Chara::Detail::CommandComponent::vf11, Chara::Detail::CommandComponent::vf9 | Chara::Detail::CommandComponent::vf11, Chara::Detail::CommandComponent::vf9 |  |
| 14 | Chara::Detail::Coordinator | +0x60 | sub_477D40, sub_47E450 | Projectile::Detail::AliveState::vf6, sub_485890 |  |
| 15 | Chara::Detail::StatusComponent | +0x18..+0x20 | sub_8A7220 | sub_4898B0, sub_4D7B40 |  |
| 16 | Chara::Detail::TriggerHolder | +0x18 | Chara::Detail::TriggerHolder::vf1, Chara::Detail::TriggerHolder::vf3, sub_479330 | Chara::Detail::TriggerHolder::vf1, Chara::Detail::TriggerHolder::vf3 |  |
| 17 | Chara::Detail::TriggerHolder | +0x28 | Chara::Detail::TriggerHolder::vf1, Chara::Detail::TriggerHolder::vf3, sub_479330 | Chara::Detail::TriggerHolder::vf1, Chara::Detail::TriggerHolder::vf3 |  |
| 18 | Input::Detail::Director | +0x200D4..+0x200DC | sub_4EDEC0, sub_829150 | sub_4EDEC0, sub_829150 |  |
| 19 | Input::Detail::Director | +0x200FC..+0x20108 | sub_4EDFB0 | sub_4EDFB0, sub_827630 |  |
| 20 | Input::Detail::Director | +0x2011C | sub_827F30, sub_829A10 | sub_827F30, sub_829A10 |  |
| 21 | Input::Detail::Director | +0x20120 | sub_829A10 | sub_827F30, sub_829A10 |  |
| 22 | Projectile::Detail::Coordinator | +0x60 | sub_47E450, sub_4980A0 | Projectile::Detail::AliveState::vf6, sub_485890 |  |
| 23 | Chara::Detail::ALS::UniqueControlComponent | +0x6C | Chara::Detail::UniqueControlComponent::vf9 | Chara::Detail::UniqueControlComponent::vf9 |  |
| 24 | Chara::Detail::ALS::UniqueControlComponent | +0x70 | Chara::Detail::ALS::UniqueControlComponent::vf9 | Chara::Detail::ALS::UniqueControlComponent::vf9 |  |
| 25 | Chara::Detail::CommandComponent | +0x40 | Chara::Detail::CommandComponent::vf21, sub_8C2070 | sub_B14220 |  |
| 26 | Chara::Detail::CommandComponent | +0x44 | Chara::Detail::CommandComponent::vf21, sub_8C2430 | sub_8BFF70 |  |
| 27 | Chara::Detail::CommandComponent | +0x48 | Chara::Detail::CommandComponent::vf21, sub_8BFDC0, sub_8BFF70 | sub_8C2430 |  |
| 28 | Chara::Detail::Coordinator | +0xB8 | Chara::Detail::Coordinator::vf26 | Chara::Detail::Coordinator::vf2 |  |
| 29 | Chara::Detail::GUL::UniqueControlComponent | +0x6C | Chara::Detail::UniqueControlComponent::vf9 | Chara::Detail::UniqueControlComponent::vf9 |  |
| 30 | Chara::Detail::JRI::UniqueControlComponent | +0x6C | Chara::Detail::UniqueControlComponent::vf9 | Chara::Detail::UniqueControlComponent::vf9 |  |
| 31 | Chara::Detail::OGR::UniqueControlComponent | +0x6C | Chara::Detail::UniqueControlComponent::vf9 | Chara::Detail::UniqueControlComponent::vf9 |  |
| 32 | Chara::Detail::PSN::UniqueControlComponent | +0x6C | Chara::Detail::UniqueControlComponent::vf9 | Chara::Detail::UniqueControlComponent::vf9 |  |
| 33 | Chara::Detail::RAV::UniqueControlComponent | +0x6C | Chara::Detail::UniqueControlComponent::vf9 | Chara::Detail::UniqueControlComponent::vf9 |  |
| 34 | Chara::Detail::RLN::UniqueControlComponent | +0x6C | Chara::Detail::UniqueControlComponent::vf9 | Chara::Detail::UniqueControlComponent::vf9 |  |
| 35 | Chara::Detail::SightControlComponent | +0xB0..+0xD8 | Chara::Detail::SightControlComponent::vf3 | Chara::Detail::SightControlComponent::vf3 |  |
| 36 | Chara::Detail::UniqueControlComponent | +0x6C | Chara::Detail::UniqueControlComponent::vf9 | Chara::Detail::UniqueControlComponent::vf9 |  |
| 37 | Chara::Detail::YOS::UniqueControlComponent | +0x6C | Chara::Detail::UniqueControlComponent::vf9 | Chara::Detail::UniqueControlComponent::vf9 |  |
| 38 | Input::Detail::Director | +0x20108 | sub_828230, sub_829790 | sub_829790 |  |
| 39 | Input::Detail::Director | +0x20110 | sub_827A80, sub_828230 | sub_82A290 |  |
| 40 | ItemActor_BLR_Claw::Factory | +0x8..+0x10 | sub_482B30 | ItemActor_BLR_Claw::Factory::vf5, ItemActor_BLR_Claw::Factory::vf6, sub_482B30, sub_4D50A0 |  |
| 41 | ItemActor_BLR_Mask::Factory | +0x8..+0x10 | sub_482B30 | ItemActor_BLR_Mask::Factory::vf5, ItemActor_BLR_Mask::Factory::vf6, sub_482B30, sub_4D50A0 |  |
| 42 | ItemActor_CDY_Knife::Factory | +0x8..+0x10 | sub_482B30 | ItemActor_CDY_Knife::Factory::vf5, ItemActor_CDY_Knife::Factory::vf6, sub_482B30, sub_4D5530 |  |
| 43 | Action::BodyHolder | +0x18 | Action::BodyHolder::vf1, Action::BodyHolder::vf3, Action::BodyHolder::vf8 +1 | Action::BodyHolder::vf1, Action::BodyHolder::vf3, Action::BodyHolder::vf8 |  |
| 44 | Detail::System | +0x0 | sub_8309F0 | Detail::System::vf1, Detail::System::vf11, Detail::System::vf12 |  |
| 45 | Detail::System->+0x54 | +0x20..+0x30 | Battle::Detail::System::Update | Battle::Detail::System::Update, Detail::DirectorMediator::vf29, Detail::DirectorMediator::vf32 |  |
| 46 | ItemActor_CDY_Knife::Factory | +0x10..+0x18 | sub_482BA0 | ItemActor_CDY_Knife::Factory::vf6, sub_482BA0, sub_4D5530 |  |
| 47 | Team::Detail::Actor | +0xF0..+0x100 | sub_886D30 | Projectile::Detail::SuspendState::vf6, sub_885C20, sub_886D30 |  |
| 48 | Action::AttackHolder | +0xA0 | Action::AttackHolder::vf1, Action::AttackHolder::vf3 | Action::AttackHolder::vf1, Action::AttackHolder::vf3 |  |
| 49 | Detail::System->+0x54 | +0x30..+0x38 | Battle::Detail::System::Update, Detail::System::vf1 | Battle::Detail::System::Update, Detail::System::vf4 |  |
| 50 | ItemActor_BLR_Claw | +0x198 | ItemActor_BLR_Claw::vf3 | ItemActor::vf2, ItemActor_BLR_Claw::vf3 |  |
| 51 | ItemActor_BLR_Mask | +0x198 | ItemActor_BLR_Mask::vf3 | ItemActor::vf2, ItemActor_BLR_Mask::vf3 |  |
| 52 | Action::AttackHolder | +0x14 | Action::AttackHolder::vf1, Action::AttackHolder::vf2 | Action::AttackHolder::vf4 |  |
| 53 | Action::HitHolder | +0x14 | Action::HitHolder::vf1, Action::HitHolder::vf2 | Action::HitHolder::vf4 |  |
| 54 | Detail::System->+0x54 | +0x10 | Battle::Detail::System::Update, Detail::DirectorMediator::vf16, Detail::System::vf1 | Battle::Detail::System::Update |  |
| 55 | ItemActor_BLR_Claw | +0x1A0 | ItemActor_BLR_Claw::vf3 | ItemActor::vf2 |  |
| 56 | ItemActor_BLR_Mask | +0x1A0 | ItemActor_BLR_Mask::vf3 | ItemActor::vf2 |  |
| 57 | ItemCoordinator::Factory | +0xC | ItemCoordinator::Factory::vf4, sub_5466D0 | sub_48DE70 |  |
| 58 | ItemCoordinator::Factory | +0x4C | sub_5466D0 | sub_48DE70 |  |
| 59 | AI::Detail::Actor | +0x58 | AI::Detail::Actor::vf11 | AI::Detail::Actor::vf11, AI::Detail::Actor::vf4 |  |
| 60 | AI::Detail::Actor | +0x6C | AI::Detail::Actor::vf11, AI::Detail::Actor::vf4 | AI::Detail::Actor::vf11, AI::Detail::Actor::vf4 |  |
| 61 | AI::Detail::Actor | +0xA0 | sub_413C70, sub_8579E0 | AI::Detail::Actor::vf11, sub_8579E0 |  |
| 62 | AI::Detail::Actor | +0xA4 | sub_4136F0, sub_413C70, sub_8579E0 | AI::Detail::Actor::vf11, sub_8579E0 |  |
| 63 | AI::Detail::Actor | +0xA8 | sub_413C70, sub_8579E0 | sub_4136F0, sub_80E470 |  |
| 64 | AI::Detail::Actor | +0xB4 | AI::Detail::Actor::vf12 | sub_B53570 |  |
| 65 | Flow::Common::FadeFactory | +0x14..+0x1C | sub_4F1580 | sub_403D00, sub_4F1580 |  |
| 66 | Flow::Common::ResetFactory | +0x14..+0x1C | sub_4F1580 | sub_403D00, sub_4F1580 |  |
| 67 | Flow::Common::WaitFactory | +0x14..+0x1C | sub_4F1580 | sub_403D00, sub_4F1580 |  |
| 68 | Training::Director | +0xAC..+0xB4 | sub_4EF7C0 | sub_4EF700, sub_BB5440 |  |
| 69 | Flow::Common::FadeFactory | +0x4 | sub_4F1580 | sub_4F1580 |  |
| 70 | Flow::Common::ResetFactory | +0x4 | sub_4F1580 | sub_4F1580 |  |
| 71 | Flow::Common::WaitFactory | +0x4 | sub_4F1580 | sub_4F1580 |  |
| 72 | Training::Director | +0xB4 | sub_BB5440 | sub_4EF700 |  |
| 73 | Training::Director | +0xB8 | sub_4EF700, sub_BB5440 | sub_BB5440 |  |
| 74 | Chara::Detail::Coordinator | +0x130 | Chara::Detail::RingInState::vf16 | Chara::Detail::RingOutState::vf16 | x |
| 75 | Chara::Detail::Coordinator | +0x138 | Chara::Detail::RingInState::vf16 | Chara::Detail::AssaultState::vf16 | x |
| 76 | Projectile::Detail::Coordinator | +0x130 | Chara::Detail::RingInState::vf16 | Chara::Detail::RingOutState::vf16 | x |
| 77 | Projectile::Detail::Coordinator | +0x138 | Chara::Detail::RingInState::vf16 | Chara::Detail::AssaultState::vf16 | x |
| 78 | Projectile::Detail::Manager | +0x130 | Chara::Detail::RingInState::vf16 | Chara::Detail::RingOutState::vf16 | x |
| 79 | Projectile::Detail::Manager | +0x138 | Chara::Detail::RingInState::vf16 | Chara::Detail::AssaultState::vf16 | x |
| 80 | Detail::System->+0x54 | +0x38 | Detail::DirectorMediator::vf36 | Battle::Detail::System::Update, Detail::DirectorMediator::vf37 | x |
| 81 | Detail::System->+0x54 | +0x3C | Detail::DirectorMediator::vf38 | Detail::DirectorMediator::vf39, Detail::System::vf4 | x |
| 82 | Action::AttributeType | +0x4 | XG::SFTK::Prop::Enumeration::vf0 | XG::SFTK::Prop::Enumeration::vf0 | x |
| 83 | Action::AttributeType | +0x18 | XG::SFTK::Prop::Enumeration::vf0 | XG::SFTK::Prop::Enumeration::vf0 | x |
| 84 | Action::Engine::Impl | +0x0 | IMementoable_____::vf5 | XG::SFTK::Action::Engine::Impl::vf2 | x |
| 85 | Action::ActorType | +0x4 | XG::SFTK::Prop::Enumeration::vf0 | XG::SFTK::Prop::Enumeration::vf0 | x |
| 86 | Action::ActorType | +0x18 | XG::SFTK::Prop::Enumeration::vf0 | XG::SFTK::Prop::Enumeration::vf0 | x |
| 87 | Detail::System->+0x54 | +0x1C | Detail::DirectorMediator::vf21 | Detail::DirectorMediator::vf25 | x |
| 88 | Team::Detail::Actor | +0x130 | Chara::Detail::RingInState::vf16 | Chara::Detail::RingOutState::vf16 | x |
| 89 | Team::Detail::Actor | +0x138 | Chara::Detail::RingInState::vf16 | Chara::Detail::AssaultState::vf16 | x |

### (d) Heap leftovers

Per constructed class: words inside a saved range (memento-recorded or an extra) that its constructor tree never writes. `upd` marks words the update writes (garbage only until the first update: C5's kind); the rest are never written by the constructor or the update (C1's kind: padding, allocator words, or fields a setup method writes).

| class | size | saved words | ctor words | never written by the constructor |
|---|---|---|---|---|
| Action::Component | ? | 180 | 190 | +0x88..+0x90, +0x128 |
| Chara::Actor | ? | 17 | 22 | +0x60..+0xA4 |
| Chara::Detail::ActionComponent | ? | 764 | 28 | +0x20..+0x34 upd, +0x34..+0x40, +0x40..+0x88 upd, +0x88..+0x90, +0xA4..+0x138, +0x18C..+0x29C, +0x2B0..+0x334, +0x408..+0x414, +0x418..+0x424 upd, +0x580..+0x588 upd, +0x5C0..+0x790, +0x790 upd, +0x794..+0x8B4, +0x8BC..+0xDE0, +0xDE0..+0xDF0 upd, +0xDF0..+0xE00, +0xE00 upd, +0xE04..+0xE38, +0xE38 upd, +0xE3C..+0xE54, +0xE54 upd, +0xE58..+0xE6C, +0xE6C..+0xE74 upd, +0xE74..+0xE84 ... (29 runs) |
| Chara::Detail::Actor | ? | 3489 | 3512 | +0x14, +0x17C, +0x1C48, +0x36A4, +0x371C |
| Chara::Detail::CommandSequencer | ? | 9 | 6 | +0xC..+0x30 |
| Chara::Detail::StatusComponent | ? | 8 | 2 | +0x20 upd, +0x24, +0x28..+0x30 upd, +0x30..+0x40 |
| ItemActor | ? | 72 | 15 | +0x60..+0xF0 upd, +0xF0..+0x110, +0x110..+0x124 upd, +0x130..+0x140, +0x140..+0x15C upd, +0x160..+0x190 upd |
| ItemActor_BLR_Claw | ? | 72 | 15 | +0x60..+0x100 upd, +0x100..+0x110, +0x110..+0x124 upd, +0x130..+0x140, +0x140..+0x15C upd, +0x160..+0x190 upd |
| ItemActor_BLR_Mask | 0x1E0 | 72 | 36 | +0x60..+0x100 upd, +0x100..+0x110, +0x110..+0x120 upd, +0x130..+0x140, +0x140..+0x150 upd, +0x180..+0x190 upd |
| ItemActor_CDY_Knife | ? | 72 | 15 | +0x60..+0x100 upd, +0x100..+0x110, +0x110..+0x124 upd, +0x130..+0x140, +0x140..+0x15C upd, +0x160..+0x190 upd |
| Light::SourceComponent | ? | 44 | 5 | +0x48..+0x54, +0x60..+0xFC |
| Projectile::Actor | ? | 17 | 15 | +0x60..+0xA4 |
| Projectile::Detail::ActionComponent | ? | 182 | 15 | +0x20..+0x34 upd, +0x34..+0x40, +0x40..+0x88 upd, +0x88..+0x90, +0xA4..+0x138, +0x18C..+0x29C, +0x2B0..+0x334, +0x408..+0x414, +0x418..+0x424 upd, +0x430, +0x448 |
| Projectile::Detail::Actor | ? | 47 | 68 | +0x14 |
| Projectile::Detail::Manager | ? | 5 | 27 | +0x84..+0x8C upd |
| Rank::Director | ? | 50 | 45 | +0xB8..+0x118 |
| Time::Director | ? | 2 | 15 | +0x4C..+0x54 |
| Training::Director | ? | 3 | 46 | +0xC0 upd |
| Vfx::Impl::Actor | ? | 6 | 15 | +0x58..+0x60, +0x60..+0x70 upd |
| Vfx::PostEffectActor | ? | 1 | 15 | +0x2C upd |

### (e) Pointer-valued words inside saved ranges

Words the update writes with a pointer value (heap: an object or buffer address; image: a vftable or static) inside a memento or an extra, with their hash status.

| owner | range | pointer | memento | extra | hashed | written by |
|---|---|---|---|---|---|---|
| AI::Detail::Actor | +0x94 | image | record |  | unmapped | sub_8579E0 |
| AI::Detail::Actor | +0x210 | image | record |  | unmapped | sub_8579E0 |
| Action::Component | +0x40 | heap | yes |  | owner entry | sub_45EEE0, sub_88B110 +1 |
| Action::Component | +0x44 | heap | yes |  | owner entry | sub_45EEE0, sub_88B200 +1 |
| Action::Component | +0x48..+0x50 | heap | yes |  | owner entry | sub_45EEE0, sub_88B430 |
| Action::Component | +0x54 | heap | yes |  | owner entry | sub_88B200, sub_88B430 |
| Action::Component | +0x64 | heap | yes |  | owner entry | sub_88B200, sub_88B430 |
| Action::Component | +0x74 | heap | yes |  | owner entry | sub_88B200, sub_88B430 |
| Action::Component | +0x84 | heap | yes |  | owner entry | Action::Component::vf30, sub_88B200 +1 |
| Action::Component | +0x98 | heap | yes |  | owner entry | Action::Component::vf86, sub_47ABE0 |
| Action::Component | +0x2A4 | heap | yes |  | owner entry | Action::Component::vf86, sub_47AD20 |
| Action::Component | +0x3FC | heap | yes |  | owner entry | Action::Component::vf86, sub_47AD80 +1 |
| Action::Component->+0x2A0 | +0x34 | image | restore |  | owner entry | sub_47AD20 |
| Action::Component->+0x3F8 | +0x20 | image | restore |  | owner entry | sub_47AD80 |
| Action::Component->+0x94 | +0x38 | image | restore |  | owner entry | sub_47ABE0 |
| Chara::Detail::ActionComponent | +0x40 | heap | yes |  | owner entry | sub_45EEE0, sub_88B110 +1 |
| Chara::Detail::ActionComponent | +0x44 | heap | yes |  | owner entry | sub_45EEE0, sub_88B200 +1 |
| Chara::Detail::ActionComponent | +0x48..+0x50 | heap | yes |  | owner entry | sub_45EEE0, sub_88B430 |
| Chara::Detail::ActionComponent | +0x54 | heap | yes |  | owner entry | sub_88B200, sub_88B430 |
| Chara::Detail::ActionComponent | +0x64 | heap | yes |  | owner entry | sub_88B200, sub_88B430 |
| Chara::Detail::ActionComponent | +0x74 | heap | yes |  | owner entry | sub_88B200, sub_88B430 |
| Chara::Detail::ActionComponent | +0x84 | heap | yes |  | owner entry | Action::Component::vf30, sub_88B200 +1 |
| Chara::Detail::ActionComponent | +0x98 | heap | yes |  | owner entry | Action::Component::vf86, sub_47ABE0 |
| Chara::Detail::ActionComponent | +0x2A4 | heap | yes |  | owner entry | Action::Component::vf86, sub_47AD20 |
| Chara::Detail::ActionComponent | +0x3FC | heap | yes |  | owner entry | Action::Component::vf86, sub_47AD80 +1 |
| Chara::Detail::ActionComponent | +0x584 | heap | yes |  | owner entry | sub_4087B0 |
| Chara::Detail::ActionComponent | +0xDE0..+0xDF0 | heap | no | E3 | extra | sub_8E6D90 |
| Chara::Detail::ActionComponent | +0xE6C..+0xE74 | heap | no | E3 | extra | Chara::Detail::ActionComponent::vf8 |
| Chara::Detail::ActionComponent->+0x2A0 | +0x34 | image | restore |  | owner entry | sub_47AD20 |
| Chara::Detail::ActionComponent->+0x3F8 | +0x20 | image | restore |  | owner entry | sub_47AD80 |
| Chara::Detail::ActionComponent->+0x94 | +0x38 | image | restore |  | owner entry | sub_47ABE0 |
| Chara::Detail::Actor | +0x60..+0x70 | heap | yes | E4 | L+P | sub_88D180 |
| Chara::Detail::Actor | +0x70 | heap | yes | E4 | L+P | sub_88CF90, sub_8DF660 |
| Chara::Detail::Actor | +0x7C | heap | yes | E4 | L+P | sub_88CF90, sub_8DF660 |
| Chara::Detail::Actor | +0xF0 | heap | yes |  | L+P | sub_446930, sub_886D30 +1 |
| Chara::Detail::Actor | +0x110 | heap | yes |  | L+P | sub_446930, sub_8D27A0 |
| Chara::Detail::Actor | +0x118 | heap | yes |  | L+P | sub_446930, sub_8D27A0 |
| Chara::Detail::Actor | +0x170 | heap | yes |  | L+P | Chara::Detail::ForwardState::vf16, sub_8D9C00 |
| Chara::Detail::Actor | +0x174 | heap | yes |  | L+P | sub_8D9C00 |
| Chara::Detail::Actor | +0x178 | heap | yes |  | L+P | Chara::Detail::Actor::vf28 |
| Chara::Detail::Actor | +0xB80..+0xB90 | heap | yes |  | no | sub_45EEE0 |
| Chara::Detail::Actor | +0xD80..+0xD90 | heap | yes |  | no | sub_44C120 |
| Chara::Detail::Actor | +0x1A90 | heap | yes |  | L+P | sub_8D54A0 |
| Chara::Detail::Actor | +0x1ABC..+0x1AC8 | heap | yes |  | L+P | Chara::Detail::BlowState::vf16, sub_8DF660 |
| Chara::Detail::Actor | +0x1ADC | heap | yes |  | L+P | Chara::Detail::SkillState::vf16, sub_8DFCF0 |
| Chara::Detail::Actor | +0x1AF0..+0x1AF8 | heap | yes |  | L+P | sub_8DC030 |
| Chara::Detail::Actor | +0x1AF8 | heap | yes |  | L+P | sub_8D3240 |
| Chara::Detail::Actor | +0x1BD0 | heap | yes |  | L+P | sub_8DC030 |
| Chara::Detail::Actor | +0x1C28 | image | yes |  | L only | sub_8DD170 |
| Chara::Detail::Actor | +0x1C3C | heap | no | E2 live | - | sub_4E9310, sub_8DD170 |
| Chara::Detail::Actor | +0x1C40 | heap | no | E2 live | - | sub_4E9310, sub_534B30 +1 |
| Chara::Detail::Actor | +0x36B0..+0x36BC | heap | no | E2 | extra | sub_885200 |
| Chara::Detail::Actor | +0x36F4 | heap | no | E2 | extra | sub_8DDE50 |
| Chara::Detail::Actor->+0x3690 | +0x18 | heap | yes |  | owner entry | Chara::Detail::TurnCState::vf16, sub_8AAFC0 |
| Chara::Detail::Coordinator | +0x68 | heap | yes |  | unmapped | sub_477D40, sub_47E450 |
| Chara::Detail::Coordinator | +0x6C | heap | yes |  | unmapped | Chara::Detail::Coordinator::vf3, sub_477D40 +1 |
| Chara::Detail::Coordinator | +0x7C | heap | yes |  | unmapped | Chara::Detail::Coordinator::vf3, sub_477D40 |
| Chara::Detail::GemControlComponent->+0x188 | +0x0 | heap | yes |  | owner entry | sub_487570, sub_487B80 |
| Chara::Detail::GemControlComponent->+0x188 | +0x4 | heap | restore |  | owner entry | sub_487570, sub_487B80 |
| Chara::Detail::GemControlComponent->+0x188->+0x0 | +0x4 | heap | restore |  | owner entry | sub_487BD0 |
| Chara::Detail::GemControlComponent->+0x194 | +0x0 | heap | yes |  | owner entry | sub_487570, sub_487B80 |
| Chara::Detail::GemControlComponent->+0x194 | +0x4 | heap | restore |  | owner entry | Chara::Detail::GemControlComponent::vf3, sub_487570 +1 |
| Chara::Detail::GemControlComponent->+0x194->+0x0 | +0x4 | heap | restore |  | owner entry | sub_487BD0 |
| Chara::Detail::StatusComponent | +0x20 | heap | yes |  | owner entry | Chara::Detail::StatusComponent::vf4, sub_8A8160 |
| Chara::Detail::StatusComponent | +0x28 | heap | yes |  | owner entry | sub_8A8160 |
| Chara::Detail::StatusComponent | +0x2C | heap | yes |  | owner entry | sub_4D4370, sub_8A8160 |
| Detail::System->+0x24 | +0x84 | heap | no | E10 | extra | sub_403D00, sub_404080 |
| Detail::System->+0x54 | +0x18 | heap | no | E6 | extra | sub_8304A0, sub_830590 +1 |
| ItemActor | +0x114 | heap | yes |  | L+P | ItemActor::vf15 |
| ItemActor | +0x118 | heap | yes |  | L+P | ItemActor::vf16 |
| ItemActor | +0x11C | heap | yes |  | L+P | ItemActor::vf17 |
| ItemActor | +0x150 | heap | yes |  | L+P | ItemActor::vf11, ItemActor::vf25 +1 |
| ItemActor | +0x160..+0x190 | heap | yes |  | L+P | sub_858030 |
| ItemActor_BLR_Claw | +0x114 | heap | yes |  | L+P | ItemActor::vf15 |
| ItemActor_BLR_Claw | +0x118 | heap | yes |  | L+P | ItemActor::vf16 |
| ItemActor_BLR_Claw | +0x11C | heap | yes |  | L+P | ItemActor::vf17 |
| ItemActor_BLR_Claw | +0x150 | heap | yes |  | L+P | ItemActor::vf11, ItemActor::vf25 +1 |
| ItemActor_BLR_Claw | +0x160..+0x190 | heap | yes |  | L+P | sub_858030 |
| ItemActor_BLR_Mask | +0x114 | heap | yes |  | L+P | ItemActor::vf15 |
| ItemActor_BLR_Mask | +0x118 | heap | yes |  | L+P | ItemActor::vf16 |
| ItemActor_BLR_Mask | +0x11C | heap | yes |  | L+P | ItemActor::vf17 |
| ItemActor_BLR_Mask | +0x150 | heap | yes |  | L+P | ItemActor::vf11, ItemActor::vf25 +1 |
| ItemActor_BLR_Mask | +0x160..+0x190 | heap | yes |  | L+P | sub_858030 |
| ItemActor_CDY_Knife | +0x114 | heap | yes |  | L+P | ItemActor::vf15 |
| ItemActor_CDY_Knife | +0x118 | heap | yes |  | L+P | ItemActor::vf16 |
| ItemActor_CDY_Knife | +0x11C | heap | yes |  | L+P | ItemActor::vf17 |
| ItemActor_CDY_Knife | +0x150 | heap | yes |  | L+P | ItemActor::vf11, ItemActor::vf25 +1 |
| ItemActor_CDY_Knife | +0x160..+0x190 | heap | yes |  | L+P | sub_858030 |
| Match::Director | +0x5C..+0x68 | heap | yes |  | L+P | Match::Director::vf8 |
| Match::Director | +0x68..+0x70 | heap | yes |  | L+P | Match::Director::vf10 |
| Match::Director | +0x7C | heap | yes |  | L+P | Match::Director::vf8 |
| Projectile::Detail::ActionComponent | +0x44 | heap | yes |  | owner entry | sub_88B200, sub_88B430 |
| Projectile::Detail::ActionComponent | +0x54 | heap | yes |  | owner entry | sub_88B200, sub_88B430 |
| Projectile::Detail::ActionComponent | +0x64 | heap | yes |  | owner entry | sub_88B200, sub_88B430 |
| Projectile::Detail::ActionComponent | +0x74 | heap | yes |  | owner entry | sub_88B200, sub_88B430 |
| Projectile::Detail::ActionComponent | +0x84 | heap | yes |  | owner entry | Action::Component::vf30, sub_88B200 +1 |
| Projectile::Detail::ActionComponent | +0x98 | heap | yes |  | owner entry | Action::Component::vf86, sub_47ABE0 |
| Projectile::Detail::ActionComponent | +0x2A4 | heap | yes |  | owner entry | Action::Component::vf86, sub_47AD20 |
| Projectile::Detail::ActionComponent | +0x3FC | heap | yes |  | owner entry | Action::Component::vf86, sub_47AD80 +1 |
| Projectile::Detail::ActionComponent->+0x2A0 | +0x34 | image | restore |  | owner entry | sub_47AD20 |
| Projectile::Detail::ActionComponent->+0x3F8 | +0x20 | image | restore |  | owner entry | sub_47AD80 |
| Projectile::Detail::ActionComponent->+0x94 | +0x38 | image | restore |  | owner entry | sub_47ABE0 |
| Projectile::Detail::Actor | +0x60..+0x70 | heap | yes | E4 | L+P | sub_88D180 |
| Projectile::Detail::Actor | +0x70 | heap | yes | E4 | L+P | sub_88CF90 |
| Projectile::Detail::Actor | +0x78..+0x80 | heap | yes | E4 | L+P | sub_88CF90 |
| Projectile::Detail::Actor | +0xC0..+0xE0 | heap | record |  | L+P | sub_44C150, sub_B54480 |
| Projectile::Detail::Actor | +0x118 | heap | record |  | L+P | Projectile::Detail::Actor::vf18 |
| Projectile::Detail::Actor | +0x12C | heap | record |  | L+P | Projectile::Detail::Actor::vf25 |
| Projectile::Detail::Coordinator | +0x68 | heap | yes |  | unmapped | sub_4980A0, sub_4993D0 |
| Projectile::Detail::Coordinator | +0x6C | heap | yes |  | unmapped | Projectile::Detail::Coordinator::vf3, sub_4980A0 +1 |
| Projectile::Detail::Coordinator | +0x70 | heap | restore |  | unmapped | sub_4980A0, sub_4993D0 |
| Projectile::Detail::Manager | +0x84..+0x8C | heap | restore |  | unmapped | sub_499730 |
| Projectile::Detail::Manager->+0xA8 | +0x4 | heap | restore |  | owner entry | Projectile::Detail::Manager::vf17, sub_49CC50 +1 |
| Team::Detail::Actor | +0x5C | heap | yes |  | L+P | sub_4D4B60, sub_B4F4A0 |
| Team::Detail::Actor | +0x60 | heap | yes |  | L+P | sub_4944E0, sub_B4F4A0 |
| Team::Detail::StatusComponent | +0x20 | heap | yes |  | owner entry | sub_860E20 |
| Team::Detail::StatusComponent | +0x28 | heap | yes |  | owner entry | Team::Detail::StatusComponent::vf14, sub_860E20 |
| Team::Detail::StatusComponent | +0x2C | heap | yes |  | owner entry | sub_4D4370 |
| Team::Detail::StatusComponent | +0x30 | heap | yes |  | owner entry | Team::Detail::StatusComponent::vf19, Team::Detail::StatusComponent::vf20 +2 |
| Team::Detail::StatusComponent | +0x38..+0x40 | heap | yes |  | owner entry | Team::Detail::StatusComponent::vf21, sub_860B00 |
| Team::Detail::StatusComponent | +0x40 | heap | yes |  | owner entry | Team::Detail::StatusComponent::vf28 |
| Team::Detail::StatusComponent | +0x80 | heap | yes |  | owner entry | Team::Detail::StatusComponent::vf39 |
| Vfx::Impl::Actor | +0x60..+0x70 | heap | record |  | unmapped | Vfx::Impl::Actor::vf3, Vfx::Impl::Actor::vf4 |
| Vfx::Impl::Actor->+0x58 | +0x0 | heap | record |  | owner entry | Vfx::Impl::Actor::vf12 |
| Vfx::Impl::Actor->+0x5C | +0x0 | heap | yes |  | owner entry | Vfx::Impl::Actor::vf14, sub_87E860 |

### Cross-check against the lab and determinism logs

21 checks: reproduced 13, partly 4, missed 4.

| id | source | claim | status | evidence |
|---|---|---|---|---|
| lab-control-34 | EMBER_ROLLBACK_INGAME Results | update control [13] the slow-motion counter (System +0x54 -> +0x34) is written and in no save | reproduced | written by Battle::Detail::System::Update, XG::SFTK::Battle::Detail::System::vf1, verdict MISSING |
| lab-control-38 | EMBER_ROLLBACK_INGAME Results | update control [14] the divider (System +0x54 -> +0x38) is written and in no save | reproduced | written by XG::SFTK::Battle::Detail::DirectorMediator::vf36, verdict MISSING |
| lab-control-3C | EMBER_ROLLBACK_INGAME Results | update control [15] the flag bits (System +0x54 -> +0x3C) is written and in no save | reproduced | written by XG::SFTK::Battle::Detail::DirectorMediator::vf38, verdict MISSING |
| lab-vfx-unlink | EMBER_ROLLBACK_INGAME Results (OPEN) | a Vfx object leaves its container's live list (+0x87C {head, size}) outside the reclaim (slot 14) | partly | writers of Container +0x87C..+0x884: sub_49CC50 |
| lab-decorfx | EMBER_ROLLBACK_INGAME Results | DecorFx actors (stage effects) are in no memento | reproduced | 58 DecorFx::Detail::Actor words written, 0 in a memento |
| det-C1a | EMBER_DETERMINISM C1 | fighter +0x1C48 is never written by the constructor (heap leftover in the E2 tail) | reproduced | listed as a leftover |
| det-C1b | EMBER_DETERMINISM C1 | fighter +0x36A4 is never written by the constructor (heap leftover in the E2 tail) | reproduced | listed as a leftover |
| det-C1c | EMBER_DETERMINISM C1 | fighter +0x371C is never written by the constructor (heap leftover in the E2 tail) | reproduced | listed as a leftover |
| det-C3-unwritten | EMBER_DETERMINISM C3 | motion block +0x8D4 (ActionComponent +0xE94) is never written by the constructor | reproduced | listed as a leftover |
| det-C5 | EMBER_DETERMINISM C5 | fighter memento +0x1D24..+0x1D2C holds garbage at frame 0 and is written by the first update | missed | the record's object -> memento map has no entry for memento +0x1D24 |
| det-C2C3-pointers | EMBER_DETERMINISM C2/C3 | motion block pointer words (+0x820.., the Action shared_ptr +0x8B4) are written by the update | partly | pointer words found: +0x820, +0x8AC |
| det-C6 | EMBER_DETERMINISM C6 | the EmRandom seeds embedded in battle objects are the fighters' +0x1C2C (constructor writes the vftable at +0x1C28), AI::Detail::Actor +0x214, Decor::RemixComponent +0x2C; none in projectiles | partly | constructors storing the EmRandom vftable: AI::Detail::Actor +0x214, Chara::Actor +0x1C2C, Chara::Detail::Actor +0x1C2C, Chara::Detail::Actor::Memento +0x1BDC, Decor::ReactionComponent +0xCC, Decor::RemixComponent +0x2C |
| fr-E1 | BattleExtras E1 | E1 regions are written by the update and not in a memento | reproduced | 27 words written in the region, 0 of them also in a memento |
| fr-E2 | BattleExtras E2 | E2 regions are written by the update and not in a memento | reproduced | 72 words written in the region, 0 of them also in a memento |
| fr-E3 | BattleExtras E3 | E3 regions are written by the update and not in a memento | reproduced | 12 words written in the region, 0 of them also in a memento |
| fr-E4 | BattleExtras E4 | E4 regions are written by the update and not in a memento | missed | 20 words written in the region, 20 of them also in a memento |
| fr-E5 | BattleExtras E5 | E5 regions are written by the update and not in a memento | missed | 0 words written in the region, 0 of them also in a memento |
| fr-E6 | BattleExtras E6 | E6 regions are written by the update and not in a memento | reproduced | 2 words written in the region, 0 of them also in a memento |
| fr-E7 | BattleExtras E7 | E7 regions are written by the update and not in a memento | reproduced | 1 words written in the region, 0 of them also in a memento |
| fr-E8 | BattleExtras E8 | E8 regions are written by the update and not in a memento | missed | 0 words written in the region, 0 of them also in a memento |
| fr-E9 | BattleExtras E9 | embedded seeds: written, not in a memento | partly | found by constructor scan above (the update's EmRandom draws go through EmRandom's own methods: an object's seed word is written by XG::Eva::EmRandom code) |

## (f) The limits of the method

What the table cannot see, so that nobody reads "covered" or "not MISSING" as more than it is:

1. **Writes through pointers of unknown origin.** A write is attributed only when its address is an argument plus an
   offset, a global, or a pointer read from one of those. Component getters (S 0x47E910 and siblings: a type-id lookup
   in the actor's component map, returning a shared_ptr through an out parameter) and anything reached through a std
   container's node are not followed: the fighter's code writes most of its components' fields that way, so those
   writes land in the per-component rows only when the component's own methods make them (they mostly do), and are
   otherwise in "pointee (class unknown)" or the unresolved count. The time state (E5's owner, reached through a
   locked weak_ptr from DirectorMediator slot 13 into a stack out parameter of a virtual call) and the voice component
   (E8, Community-only getter) are not attributable at all: E5 and E8 are taken from the code, not confirmed.
2. **Over-approximated virtual calls.** A call through an object of unknown class goes to that slot of every battle
   class whose decompiled prototype takes as many arguments (FRaccie's rule, narrowed by arity: 1.29 million candidate
   edges dropped). Functions several classes share (an inherited slot) are resolved once per class, so a write made
   on the path of one class can be attributed to its siblings: the "outside the class (context mixing)" rows (a class
   whose allocation size or ring key bounds it) and the `x` rows of the MISSING list (every writer is another class's
   method). Shared_ptr releases call slot 0/1 of a control block of unknown class: every battle class's deleting
   destructor is reachable that way, which is why so many rows are "lifecycle".
3. **Run-time sizes and indices.** memcpy/memset with a variable count, and array writes with a run-time index, are
   recorded as "indexed" or whole-pointee copies, not as ranges.
4. **Order within an update.** A word written and then read in the same update is state only if some reader runs
   before the writer in a later update; the table cannot tell "recomputed every frame before use" from "carried". The
   Location components (+0x0..+0x40, the world matrix) are the clearest case: written by the component's setters,
   read by its getters, in no memento, yet the synctest's 67 clean frames with moving fighters say they are
   recomputed from memento state before they are read.
5. **Hex-Rays artefacts.** Register variables that hold `this` across a call (`v4 - 84` after a call in the projectile's
   restore S 0xB53700) decompile as uninitialised and drop out; that is why the projectile's restore shows only the
   base block and the table counts "record" (record side seen) as covered. Functions whose unused `this` is dropped
   (`__stdcall` state handlers) are handled by shifting the arguments; others with odd prototypes may be mis-mapped.
6. **Other threads.** Only the game thread's update is followed. The job workers (the fighter's hit job,
   PostAttackDetection, writes the hit vector, E2's live words) run from the JobManager's lists, which the reach
   enters through their virtual slots, so their writes are in; anything a thread does outside the battle's code
   (Resource Manager jobs, the render thread) is not.
7. **Constructors.** A constructor is a function that stores a battle class's vftable at `this`; member objects built
   by out-of-line constructors are followed only when Hex-Rays passes `this + offset` to them. Words a setup method
   (the actor's slot 3, called once after construction) writes count as "never written by the constructor": the
   leftover list over-reports, and is a list to check, not a verdict.
8. **Readers.** "Read back by gameplay code" means read by any function reached from the update whose root class is not
   a presentation class; the draw path (System slot 4) shares the over-approximated reach and was not used as
   evidence.

## 5. Re-running

The check, after any change to the extras, FlowState or the masks (Python stdlib, any machine):

```sh
python -I tools/coverage/check_coverage.py          # 0: clean; 1: MISSING remain (listed); 2: code and table disagree
python -I tools/coverage/test_check_coverage.py     # the checker's own tests (fake tables) and the source parser
```

The whole audit, after a fix that adds an extra or a mask (the facts only change when the game's code or the
extraction scripts change; the table is rebuilt from the same facts):

```sh
# facts (laptop, idalib, about 7 minutes, niced, under the guard lock); scripts in D:\sfxt-re\tools\coverage
scp D:/sfxt-re/tools/coverage/*.py D:/sfxt-re/tools/coverage/MementoTable.inc laptop:sf4/re/sfxt/corpus/audit/tools/
ssh laptop 'cd ~/sf4/re/sfxt/corpus/audit && cp ../db/steam/SFTK.exe.unpacked.exe.i64 db/s.i64 && rm -rf out && mkdir out &&
  tmux new -d -s sfxt-audit "~/ai/ram-lock run \"sfxt coverage audit\" -- nice -n 15 ~/sf4/ida-venv/bin/python -I tools/reach.py db/s.i64 out > out/run.txt 2>&1"'
scp laptop:sf4/re/sfxt/corpus/audit/out/facts.json D:/sfxt-re/coverage/facts.json
# the table, the JSON and the generated sections (this repo)
python -I tools/coverage/coverage_table.py D:/sfxt-re/coverage/facts.json --json tools/coverage/state_coverage.json --md <tables.md>
```

Then replace section 4's generated part with `<tables.md>` and update sections 1 and 2. A fix lands in the table when
the fixed range turns "covered": an added extra is read from the source (`declared.py`), so the table must be rebuilt
after the code changes; `check_coverage.py` exits 2 until it is.

## 6. Running log

- **2026-12-03, corpus.** Laptop, IDA 9.5 idalib, `~/sf4/re/sfxt/corpus` (databases copied to `db/`, one copy per
  worker under `work/`, removed after). Rate test: 500 Steam functions in 12.5 s, one worker (40/s). Full run: 8
  workers (4 per database), 21:50:20Z to 21:54:41Z. Steam 37,796 functions, 132 failures; Community 38,057, 138; all
  "call analysis failed". 182 MB of text per side, 25 MB as tar.gz. Name carry-over 6.9 s: hash pass 20,164, callgraph
  passes 12,891 (5 rounds). Copied to `D:\sfxt-re\corpus`.
- **2026-12-03, audit.** Laptop, `~/sf4/re/sfxt/corpus/audit` (private Steam database copy `db/s.i64`), seven runs while
  the method was built; the last one (the facts used here, `D:\sfxt-re\coverage\facts.json`, 23 MB) took 426 s: RTTI
  3,299 vftables / 2,716 classes; reach 4,749 functions before typing, 4,748 after two type passes (4,917 and 4,915
  prototypes applied; argument drops at call sites 12,906 -> 0); effects: 164,450 write and 219,667 read entries over
  4,748 functions, 923 stack maps, 15,168 write chains broken at an argument the caller cannot name; 53 memento
  classes (52 table rows, one nested); 267 constructed classes, 17 with an allocation size. Changes between runs, for
  a successor: arity filter on fallback targets and no memento records in the update (run 2: the input director's
  0x20020-byte record had been counted as an update write of 107 classes); typing every fallback candidate before the
  arity check (run 3); stack slots and the weak_ptr lock model (run 5: the control words [14] and [15] appeared);
  `__stdcall` virtual targets whose unused `this` Hex-Rays dropped (run 6: the Chara state handlers had been read as
  writing their state objects); `this` bound for constructor and memento entries whatever their convention (run 7:
  the fighter constructor's 3,512 words).
- **Next steps** (in order of value): follow component getters (map each getter's type-id global to its component
  class: it turns most of the fighter's "pointer of unknown origin" writes into attributed ones and confirms or clears
  F4); resolve the component sub-memento calls in the fighter's record the same way (C5); learn pointer-field pointee
  classes from constructors (the "pointee" bulk); check F3's input words and F1's [7] in the lab.
