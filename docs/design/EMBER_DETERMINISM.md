# Determinism across processes: what two healthy copies must agree on, and the running log

Status: 2026-12-03, branch `ember/determinism` (from `ember/game` 8f158274). Rung R3 of EMBER_ROLLBACK_CORE.md section 7
needs this: two copies fed the same inputs must hold the same Peers-scope state hash on every frame, from frame 0 to the
match's end, and the simulation (positions, health, meter, RNG draws, projectile spawns, round results) must be
bit-identical. The in-game synctest (rung R2) compares within one process and cannot see what only differs between two.

## 1. The tool: reference-run records and `tools/refdiff.py`

A reference run is a lab battle at synctest depth 0 (`SFXT_SYNCTEST=0`: every frame played and saved, none restored).
With `SFXT_LAB_FRAMES=1` the lab writes `<data dir>\frames-<battle>.txt` (`src/lab/FrameRecord.hxx` has the format):
per state frame the inputs the update before it was fed, whether the frame ignores the inputs, the sim RNG stream, the
frame key's spawn clock, both scopes' hashes, and per scope every part's entry count, stale count and hash sum (a memento
ring class or a gap list row: exactly what the scope's hash folds, so the sums do not depend on the order objects are
met in). `SFXT_LAB_FRAMES=2` adds every entry's own hash; `SFXT_LAB_FRAME_DUMPS=<a>-<b>` writes both scopes' hashed
bytes of those frames as state dumps (`ref-<battle>-<frame>-local.txt`, `-peers.txt`).

```sh
python -I tools/refdiff.py runs/a runs/b                     # two runs' folders, battle by battle
python -I tools/refdiff.py a/frames-2.txt b/frames-1.txt     # a rematch against a first battle
python -I tools/refdiff.py a b --dumps-a a --dumps-b b       # down to byte ranges where dumps exist
```

It prints, per battle, the first differing frame of the inputs, the ignored flag, the stream, the clock and each scope,
the parts that differ at each scope's first difference (and with entries, whether they differ in state or only in the
order met), every part that ever differs with its first frame and frame count, and with dumps the first dumped frame
that differs, per part and entry, as byte runs. Exit 0: every compared frame agrees in Peers, stream, clock and ignored
flag (`--local`: Local too); 1: something differs; 3: the inputs differ (not the same battle) or nothing was compared;
2: bad usage. Tests: `tools/test_refdiff.py` (fake records and dumps), `tests/lab/frame_record_test.cxx` (the lines).

Runs: `laptop-setup\windows\sfxt-det-run.ps1` (desktop, rig `D:\sfxt-test\det`) and `laptop-setup/linux/sfxt-det-run.sh`
(laptop under Proton, rig `~/sf4/scratch/sfxt/det`): both reset the game's Documents from the same `documents-base`
before each run, default to the reference run with the record on, ELV/0, Ryu/Guile v Ken/Dhalsim, bot `supers,3`.

## 2. Pairs run and what differed (the running log)

All on 2026-12-03, Ryu/Guile v Ken/Dhalsim, ELV/0, bot `supers,3`, battle seed 5eed0000, one full match (result at
frame 10487, side 1, rounds 1-2, in every run). `d` = Windows desktop, `x` = laptop under Proton, same Community exe
(sha256 13d70093...), same game files (16,983, sizes equal), same patch overlay, same Documents base.

| Commit | Pair | Frames | Inputs, stream, clock, ignored | First Peers difference | Parts (cause) |
|---|---|---|---|---|---|
| 95982cc0 | p1-a d / p1-b d | 10,921 | equal on every frame | 0, every frame | E2, E3, E9 (C1, C3); BlackOut 5263..5970 (C4) |
| 95982cc0 | p1-a d / p1-x x | 10,882 | equal on every frame | 0, every frame | as above; Chara::Detail::Actor at frame 0 only (C5) |
| 95982cc0 | p2-a d / p2-x x | 10,9xx | equal on every frame | 0 | as above; dumps at 20..24 and 5258..5266 |
| 937b2d9f | p3-a d / p3-b d | 10,920 | equal on every frame | 0, every frame | E9 only (C6): C1..C4 gone |
| 937b2d9f | i4-a d / i4-b d (Cody/Vega v Pac-Man/Cole) | 7,124 | equal on every frame | 0, every frame | E9 only; result frame 6660, side 0, 2-0, both |
| 937b2d9f | t4-a d / t4-b d (Kazuya/Heihachi v Mega Man/Raven) | 10,873 | equal on every frame | 0, every frame | E9 only; result frame 10445, side 1, 1-2, both |

The simulation agreed in every pair: the inputs fed, the sim RNG stream, the spawn clock, which frames ignore the
inputs, every Peers memento of every fighter, projectile, team, director (all but BlackOut's pointer words, C4) on every
frame, and the result frame and score. What differed was each process's heap: words no code writes and pointers.

## 3. Causes found

| # | What differs | Where | Why | Treatment |
|---|---|---|---|---|
| C1 | E2 fighter tail +0x18, +0x1A74, +0x1AEC (fighter +0x1C48, +0x36A4, +0x371C), all four fighters, whole battle | heap leftovers: Windows garbage, zeros or "MN_M" under Proton, 2/0 in the two-copy runs | the constructor (Steam 0x8DD8F0) writes every word of the tail but these three: the allocator words of the std::vectors at +0x1C3C and +0x3698 (std::allocator is stateless: never read) and +0x371C, the padding after the memento ring that ends the 0x3720-byte object (malloc 0x3730, 16-aligned) | masked PeersOnly (`kTailUnwritten`): provably never read |
| C2 | E3 motion block +0x8B4..+0x8BC | heap pointers from the intro on | the current Action shared_ptr; the port read FRaccie's kMotionAction (counted from the block) as an ActionComponent offset, so the restore wrote the live shared_ptr back raw (his R6025 crash) and left block +0x2F4 (track record 14) live instead | **bug fixed**: `kMotionAction = kMotionBegin + 0x8B4`; the existing Both mask and the restore's live copy now cover the right bytes |
| C3 | E3 motion block +0x820, +0x844, +0x854, +0x874..+0x87C (pointers), +0x8D4..+0x8E0 (garbage) | from the intro / from frame 0 | the constructor (0x8E74D0) lays out {pointer, -1, -1, 0} records at +0x820, +0x830, +0x844, +0x854, +0x864 and a pointer pair at +0x874; it never writes +0x8D4..+0x8E0 ("opFlags" text in one copy) | masked PeersOnly (`kMotionPointers`, `kMotionUnwritten`) |
| C4 | BlackOut::Director +0x14..+0x18, frames 5263..5970 (a super) | heap pointers | the director's vector at +0x10 holds elements during a blackout; X6 had seen only its first word differ (empty then) | the whole vector masked Both (`Vectors<1>(0x10)`), as every entry-owned vector |
| C5 | Chara::Detail::Actor memento +0x1D24..+0x1D2C, frame 0 only | garbage at frame 0, 0x0000c000 from frame 1 on in every run | written by the battle's first update, uninitialised before it | open (section 5) |
| C6 | E9 embedded seeds: 7 to 11 on the desktop, 4 under Proton | the seed scan | the record's owners (377d6903) show the extra ones at Projectile::Detail::Actor +0x18C, +0x2FC, +0x45C in some of the 16 projectiles, never drawn (constant all battle); the real ones are the four fighters' +0x1C2C (constructor 0x8DD8F0 writes the EmRandom at +0x1C28). The per-class scan reads the first instance up to its memento's size, past the object into heap blocks holding stale EmRandom vftables (freed menu objects on Windows), and a restore wrote into that foreign memory | **fixed** (e96aeabe): an offset is kept only where every instance of the class has the EmRandom at the first save |
| C7 | Local scope only: Vfx::Impl::Container arenas from the first effect spawns (frame 22) | which pool slot each effect takes, so the spawn ids at a slot | the containers' free order differs per process (two effects of the intro land in swapped slots, a slot used in one copy is empty in the other) | presentation: the container is masked in Peers; every Vfx::Impl::Actor memento (hashed whole in both scopes) and every gameplay memento agree for the whole battle, so no effect's slot feeds gameplay. It is why the in-game synctest's Vfx reclaim mismatch lands on a different frame per process: the reclaim defect itself is the lab's (EMBER_ROLLBACK_INGAME.md) |

Clock reads (IDA, Steam database): `timeGetTime`, `GetTickCount`, `QueryPerformanceCounter`, `GetSystemTimeAsFileTime`
are called from no function in the battle's code ranges (0x82xxxx..0x8Bxxxx, 0xB5xxxx); their callers are the network
layer, video, Scaleform, the CRT, the UI EmRandom (Setting +0x70, R19: written by the lab's seed patch, "seed
written") and replay names. The reference runs agree: nothing in the simulation depends on time.

## 4. The repeatable check

`tools/determinism-check.py` (desktop, Python stdlib) runs, per battle set, a `same` pair (two desktop runs one after
the other) and a `cross` pair (a desktop run and a laptop Proton run at the same time), fetches the laptop's records and
diffs each pair with `refdiff.py`:

```sh
python -I tools/determinism-check.py --out D:/sfxt-test/det/check1 --sets projectiles,items,tekken,floors --pairs same,cross
python -I tools/determinism-check.py --list      # the sets: projectiles (Ryu/Guile v Ken/Dhalsim, ELV/0), items
                                                 # (Cody/Vega v Pac-Man/Cole, ELV/0), tekken (Kazuya/Heihachi v Mega
                                                 # Man/Raven, ELV/0), floors (Ryu/Guile v Ken/Dhalsim, MSR/0)
```

Expected: every pair `RESULT EQUAL` (Peers hash, stream, clock and ignored flag equal on every common frame, both runs
reach the result), and `DETERMINISM CHECK PASS`. A run that does not reach the result makes the pair INCOMPLETE (exit
3); a difference fails it (exit 1). The laptop run waits for the shared display claim (up to 90 minutes).

**Result, 2026-12-03, bdafd0fc (all fixes in), check1:**

| Set | Pair | Frames compared | Verdict |
|---|---|---|---|
| projectiles (Ryu/Guile v Ken/Dhalsim, ELV/0) | same (desktop twice) | 10,982 | **EQUAL** on every frame, frame 0 included |
| projectiles | cross (desktop, Proton) | 10,932 | equal on every frame but frame 0: Chara::Detail::Actor (C5) only |
| items, tekken, floors | same and cross | - | not run: the desktop's free commit fell to 16 GB (another process took 17 GB), under the 20 GB floor for a run; the check refused and was stopped |

Before the E9 fix, with the other masks in (937b2d9f): items and tekken desktop pairs (7,124 and 10,873 frames) differed
in E9 only, as projectiles did; so with e96aeabe they are expected EQUAL, not yet shown.

## 5. What remains

- **C5, frame 0 only.** Chara::Detail::Actor's memento +0x1D24..+0x1D2C holds garbage in the state before the battle's
  first update and 0x0000c000 from frame 1 on in every run; the two-copy runs saw it too ("fighter +0x1d24"). Frames
  1.. agree, so it does not feed the simulation, but R3's "frame-0 peer hash equal" fails on it. Next: name the actor
  field behind that memento word (the fighter's memento record, IMementoable at +0x54) and zero it at Bind, before the
  first save; masking it would hide a word the simulation writes every frame.
- **E9's scan stays a scan.** Kept only where every instance agrees, a class with one instance can still take a stale
  vftable past its end. The typed answer is a table of the classes that embed an EmRandom, from the constructors that
  write its vftable (Steam: Chara::Detail::Actor +0x1C28 at 0x8DD8F0, AI::Detail::Actor +0x210 at 0x8579E0,
  Decor::RemixComponent +0x28 at 0x88F3D0, five more constructors at 0x857E90, 0x88F4C0, 0x88FB90, 0x88FCC0, 0x898850
  not yet named). For the lab engineer, who owns BattleExtras.
- **C7, the Vfx pools' free order** differs per process from the first spawns. It is presentation (proved by the Peers
  and Vfx::Impl::Actor agreement above), but the free order itself was not traced to its source (the containers'
  slot allocation, a thread, or the heap order of the effects' resources): the reason the lab's Vfx reclaim mismatch
  moves between runs, not a cause of it.
- **For the lab:** the X6 discovery runs `d2-items` and `d2-tekken` (laptop, `~/sf4/scratch/sfxt/lab/runs`) logged
  `match: forcing picks RYU,GUL,KEN,DSM`: the items and Tekken battles were never discovered. The reference runs here
  (i4, t4) did play them, and their Peers scopes agree between processes.
- **Thermo-nuclear (own diff):** `FrameRecord`'s part collector repeats what `BattleImages` does for the Local scope
  (parts, ordinals, kept bytes) for both scopes; one collector serving both would delete one of them (severity 6).
- **Menu history and focus pairs** were not run: the desktop rules allow no input but the test presses that walk the
  main menu, and the only heap perturbation done is a different process (each run's own heap) and Windows against
  Proton. A rematch (MATCHES=2: a second battle in a process that played one) against a first battle is the next cheap
  perturbation (`refdiff.py a/frames-2.txt b/frames-1.txt`).
