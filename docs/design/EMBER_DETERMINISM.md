# Determinism across processes: what two healthy copies must agree on, and the running log

Status: 2026-12-03, branches `ember/determinism` (from `ember/game` 8f158274) and `ember/determinism-2` (from `ember/game`
a92cb53d: C5 fixed, E9's table, the concurrent matrix). Rung R3 of EMBER_ROLLBACK_CORE.md section 7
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
`INSTANCE=1|2` runs two copies per machine at once (own data folder, instance id 4 + n; on the laptop its own Proton
prefix), `PRE=<mask>,...` sends in-process presses before the walk into the Versus. Neither takes a lock (no global
input); the laptop script waits up to 30 minutes for a 1-minute load under 14 and fewer than 8 SFTK.exe.

## 2. Pairs run and what differed (the running log)

All on 2026-12-03, Ryu/Guile v Ken/Dhalsim, ELV/0 unless the row says, bot `supers,3`, battle seed 5eed0000, one full
match (result at frame 10487, side 1, rounds 1-2, in every run). `d` = Windows desktop, `x` = laptop under Proton, same Community exe
(sha256 13d70093...), same game files (16,983, sizes equal), same patch overlay, same Documents base.

| Commit | Pair | Frames | Inputs, stream, clock, ignored | First Peers difference | Parts (cause) |
|---|---|---|---|---|---|
| 95982cc0 | p1-a d / p1-b d | 10,921 | equal on every frame | 0, every frame | E2, E3, E9 (C1, C3); BlackOut 5263..5970 (C4) |
| 95982cc0 | p1-a d / p1-x x | 10,882 | equal on every frame | 0, every frame | as above; Chara::Detail::Actor at frame 0 only (C5) |
| 95982cc0 | p2-a d / p2-x x | 10,9xx | equal on every frame | 0 | as above; dumps at 20..24 and 5258..5266 |
| 937b2d9f | p3-a d / p3-b d | 10,920 | equal on every frame | 0, every frame | E9 only (C6): C1..C4 gone |
| 937b2d9f | i4-a d / i4-b d (Cody/Vega v Pac-Man/Cole) | 7,124 | equal on every frame | 0, every frame | E9 only; result frame 6660, side 0, 2-0, both |
| 937b2d9f | t4-a d / t4-b d (Kazuya/Heihachi v Mega Man/Raven) | 10,873 | equal on every frame | 0, every frame | E9 only; result frame 10445, side 1, 1-2, both |
| 664e80be..ccc445b9 | c5-d d / c5-x x, started together | 10,833 | equal on every frame | **none: equal on every frame, frame 0 included** | C5 gone: memento +0x1D28 reads 0x0000c000 at frame 0 in all four fighters on both machines (dumps of frames 0 and 1); E9 now holds the AI actors' seeds too (equal) |
| ccc445b9 | pre-test2 x (menu detour `PRE=2,40,80,1`) / c5-x x | 10,774 | equal on every frame | none | another menu history before the Versus: equal |
| ccc445b9 | items same0 d / d, concurrent, run on through rematches (killed at about 29,150 frames) | 29,149 | equal to frame 14,354 | 14,355 (the third match's outro) | not the simulation: the run script's clock-timed confirm presses skip the winner's outro on different frames (BattleOver 14,508 / 14,506, MatchRestart 14,668 / 14,652); two whole matches before it agree. Rematches keep the System, so the lab's record runs on through them; one match per run from here |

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
| C5 | Chara::Detail::Actor memento +0x1D24..+0x1D2C, frame 0 only | garbage at frame 0 (0, 1.0f, 0.0526f per fighter and process), 0x0000c000 from frame 1 on in every run | memento +0x1D28 is the fighter's ActionComponent +0x128 = Action::AttackHolder +0x98 (the holder is ActionComponent +0x90; the fighter's memento copies its +0x18..+0x9C, sub_496330), the attack flags word: the holder's constructor (S 0x478900, C 0x478D00) memsets +0x18..+0x98 and never writes it; its per-frame reset (vf3, S 0x88CC50) and full reset (vf1) write 0xC000, vf8 ORs an attack's bits 14..17 in | **fixed** (664e80be): BattlePatches hooks the constructor and writes 0xC000 after it (the resets' value), always on as R22; the owner is the constructor, not the launch (the fighters do not exist at launch) nor the bind (projectiles' holders are made mid-battle); proof below (c5-d / c5-x) |
| C6 | E9 embedded seeds: 7 to 11 on the desktop, 4 under Proton | the seed scan | the record's owners (377d6903) show the extra ones at Projectile::Detail::Actor +0x18C, +0x2FC, +0x45C in some of the 16 projectiles, never drawn (constant all battle); the real ones are the four fighters' +0x1C2C (constructor 0x8DD8F0 writes the EmRandom at +0x1C28). The per-class scan reads the first instance up to its memento's size, past the object into heap blocks holding stale EmRandom vftables (freed menu objects on Windows), and a restore wrote into that foreign memory | **fixed** (e96aeabe): an offset is kept only where every instance of the class has the EmRandom at the first save; **replaced** (526638c8) by a table: the SEED rows of BattleAddresses.inc (section 5), checked against a live scan by lab/SeedAudit |
| C7 | Local scope only: Vfx::Impl::Container arenas from the first effect spawns (frame 22) | which pool slot each effect takes, so the spawn ids at a slot | the containers' free order differs per process (two effects of the intro land in swapped slots, a slot used in one copy is empty in the other) | presentation: the container is masked in Peers; every Vfx::Impl::Actor memento (hashed whole in both scopes) and every gameplay memento agree for the whole battle, so no effect's slot feeds gameplay. It is why the in-game synctest's Vfx reclaim mismatch lands on a different frame per process: the reclaim defect itself is the lab's (EMBER_ROLLBACK_INGAME.md)  **Source and end (2026-12-03, second engineer):** the battle's job lists ran one order key's jobs on the job manager's worker threads and the game thread at once (`JobList_RunWithWorkers`, S 0x7A4EF0), so two spawns of one update took slots in a racing order; since 51fec81d SimFrame runs simulated updates with the worker switch cleared (scheduler +0x40) and the order is the list's. The containers' free lists hold no menu leftovers: they agree at frame 0 between a desktop and a Proton process. Re-measured on the final build: Vfx::Impl::Container and Vfx::Impl::Actor agree in Local on every frame of every pair (section 4); gone, no reset at bind needed |
| C8 | Chara::Detail::Actor memento +0x12C (fighter +0x17C), the whole battle, Local only | 0x0aefffff on the desktop, 0 under Proton (c5-d / c5-x frame 0) | named by the coverage audit (EMBER_STATE_COVERAGE.md F9, `ember/coverage` 3833342e): the constructor (S 0x8DD8F0) writes +0x170, +0x174, +0x178 and memsets from +0x180 (a 16-aligned array), so +0x17C is alignment padding; the update never writes it | already masked PeersOnly: it is FRaccie's per-machine word `HisWord(0x128)` in HashMasks.cxx, so it never reached a Peers difference; padding no code reads, so the mask is the treatment (as C1), no write needed |

Clock reads (IDA, Steam database): `timeGetTime`, `GetTickCount`, `QueryPerformanceCounter`, `GetSystemTimeAsFileTime`
are called from no function in the battle's code ranges (0x82xxxx..0x8Bxxxx, 0xB5xxxx); their callers are the network
layer, video, Scaleform, the CRT, the UI EmRandom (Setting +0x70, R19: written by the lab's seed patch, "seed
written") and replay names. The reference runs agree: nothing in the simulation depends on time.

## 4. The repeatable check

`tools/determinism-check.py` (desktop, Python stdlib) runs reference pairs of one lab battle and diffs each pair with
`refdiff.py`. Both runs of a pair start at the same time, each machine runs two copies at once (instances 1 and 2 of its
rig script: own data folder, instance id 4 + n, launcher tree; on the laptop its own Proton prefix `pfx-2` too), and
pairs whose machine slots are free run together:

| Pair | Runs | What it perturbs |
|---|---|---|
| `same` | two desktop copies | the process (each its own heap) and the copy beside it |
| `cross` | a desktop copy and a laptop Proton copy | the OS, the CRT heap, Wine against Windows |
| `laptop` | two Proton copies | the window focus: the later window has it, the other not (each run's `focus.txt`, read with `hyprctl activewindow`, never changed) |
| `menu` | two desktop copies, the second walking into a submenu and out (`PRE=2,40,80,1`) before the Versus | the menu history before the battle |

```sh
python -I tools/determinism-check.py --out D:/sfxt-test/det/check4 --sets items,tekken,floors,projectiles --pairs same,cross,laptop --repeat 3
python -I tools/determinism-check.py --list      # the sets: projectiles (Ryu/Guile v Ken/Dhalsim, ELV/0), items
                                                 # (Cody/Vega v Pac-Man/Cole, ELV/0), tekken (Kazuya/Heihachi v Mega
                                                 # Man/Raven, ELV/0), floors (Ryu/Guile v Ken/Dhalsim, MSR/0)
```

One match per run (`--repeat N`: N matches per set and pair). A rematch keeps the game's System, so the lab's record runs
on through it, and the scripts' confirm presses on the result screen are timed by the clock: they skip the winner's
outro on different frames in two processes, so a record's frames after its first result do not line up (the items
row of section 2). A run counts only if its log forces the requested picks and stage (`match: forcing picks ...`), the
battle took the forced request (`match: request filled without the select screens`: the X6 discovery runs that
silently played the default fighters fail this) and the result was reached; otherwise its pair is INCOMPLETE (exit 3).
A Peers, stream, clock or ignored-flag difference fails it (exit 1). Neither rig takes a lock: the runs inject no global
input (the laptop's display claim is for runs that do).

**Result, 2026-12-03, bdafd0fc (all fixes in), check1:**

| Set | Pair | Frames compared | Verdict |
|---|---|---|---|
| projectiles (Ryu/Guile v Ken/Dhalsim, ELV/0) | same (desktop twice) | 10,982 | **EQUAL** on every frame, frame 0 included |
| projectiles | cross (desktop, Proton) | 10,932 | equal on every frame but frame 0: Chara::Detail::Actor (C5) only |
| items, tekken, floors | same and cross | - | not run: the desktop's free commit fell to 16 GB (another process took 17 GB), under the 20 GB floor for a run; the check refused and was stopped |

Before the E9 fix, with the other masks in (937b2d9f): items and tekken desktop pairs (7,124 and 10,873 frames) differed
in E9 only, as projectiles did; so with e96aeabe they are expected EQUAL, not yet shown.

## 5. E9's table, the seed audit

E9's seeds come from the SEED rows of `src/game/BattleAddresses.inc` (526638c8), not from a scan: the memento classes
whose objects embed an `XG::Eva::EmRandom`, at the EmRandom's offset (the seed is the next word), with their
constructors in both builds:

| Class | EmRandom at | Seed | Constructor (S / C) | Destructor (S) |
|---|---|---|---|---|
| Chara::Detail::Actor | +0x1C28 | +0x1C2C | 0x8DD8F0 / 0x8D8700 | 0x8DD170 |
| AI::Detail::Actor | +0x210 | +0x214 | 0x857E90 / 0x852CB0 | 0x8579E0 |

How verified: (1) `tools/check_addresses.py` reads each row's constructor in each exe (up to its first `ret` before
int3 padding: 0x55A and 0x10D bytes, the functions' sizes) and requires the class's vftable stored at `[reg]` and the
EmRandom vftable at `[reg + offset]`; both exes pass (146 and 156 rows). (2) An exe-wide search of the EmRandom
vftable's immediate (both exes) finds `mov [reg + disp], EmRandom` only in these two classes' constructors and
destructors, in classes no memento table lists (Decor::RemixComponent +0x28, Decor::ReactionComponent +0xC8, a
Field::Detail::Resource part +0x100, Eva's effect objects +0x9C, +0x80, +0x130), in the fighter's memento itself
(S 0x47DD40) and in the singletons. (3) `lab/SeedAudit`, run by the frame record every 10th frame, scans every live
memento object for the EmRandom vftable over its memento's size (the old scan) and sorts each find: listed (where a row
says), absent (a row's EmRandom missing), unlisted (in every object of a class at an offset no row names) or stray (in
some objects only). Unit tests: `SfxtGameBattleAddresses` (the rows), `SfxtGameBattleExtras` (only the rows' seeds are
saved), `SfxtLabSeedAudit` (the four findings). In the game: every run of the matrix logs `0 absent, 0 unlisted` (the
table and the scan agree); the strays are Projectile::Detail::Actor +0x188, +0x198, +0x2F8, +0x468 in 1 to 3 of 16
projectiles on Windows (the C6 leftovers past the object), none under Proton.

## 6. What remains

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
