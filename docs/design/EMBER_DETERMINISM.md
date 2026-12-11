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
| C5 | Chara::Detail::Actor memento +0x1D24..+0x1D2C, frame 0 only | garbage at frame 0 (0, 1.0f, 0.0526f per fighter and process), 0x0000c000 from frame 1 on in every run | memento +0x1D28 is the fighter's ActionComponent +0x128 = Action::AttackHolder +0x98 (the holder is ActionComponent +0x90; the fighter's memento copies it by value through its copy-assignment sub_496330: +0x14 first, then +0x18..+0x9C and the rest), the attack flags word: the holder's constructor (S 0x478900, C 0x478D00) memsets +0x18..+0x98 and never writes it; its per-frame reset (vf3, S 0x88CC50) and full reset (vf1) write 0xC000, vf8 ORs an attack's bits 14..17 in | **fixed** (664e80be): BattlePatches hooks the constructor and writes 0xC000 after it (the resets' value), always on as R22; the owner is the constructor, not the launch (the fighters do not exist at launch) nor the bind (projectiles' holders are made mid-battle); proof below (c5-d / c5-x) |
| C6 | E9 embedded seeds: 7 to 11 on the desktop, 4 under Proton | the seed scan | the record's owners (377d6903) show the extra ones at Projectile::Detail::Actor +0x18C, +0x2FC, +0x45C in some of the 16 projectiles, never drawn (constant all battle); the real ones are the four fighters' +0x1C2C (constructor 0x8DD8F0 writes the EmRandom at +0x1C28). The per-class scan reads the first instance up to its memento's size, past the object into heap blocks holding stale EmRandom vftables (freed menu objects on Windows), and a restore wrote into that foreign memory | **fixed** (e96aeabe): an offset is kept only where every instance of the class has the EmRandom at the first save; **replaced** (526638c8) by a table: the SEED rows of BattleAddresses.inc (section 5), checked against a live scan by lab/SeedAudit |
| C7 | Local scope only: Vfx::Impl::Container arenas from the first effect spawns (frame 22) | which pool slot each effect takes, so the spawn ids at a slot | the containers' free order differs per process (two effects of the intro land in swapped slots, a slot used in one copy is empty in the other) | presentation: the container is masked in Peers; every Vfx::Impl::Actor memento (hashed whole in both scopes) and every gameplay memento agree for the whole battle, so no effect's slot feeds gameplay. It is why the in-game synctest's Vfx reclaim mismatch lands on a different frame per process: the reclaim defect itself is the lab's (EMBER_ROLLBACK_INGAME.md)  **Source and end (2026-12-03, second engineer):** the battle's job lists ran one order key's jobs on the job manager's worker threads and the game thread at once (`JobList_RunWithWorkers`, S 0x7A4EF0), so two spawns of one update took slots in a racing order; since 51fec81d SimFrame runs simulated updates with the worker switch cleared (scheduler +0x40) and the order is the list's. The containers' free lists hold no menu leftovers: they agree at frame 0 between a desktop and a Proton process. Re-measured on the final build: Vfx::Impl::Container and Vfx::Impl::Actor agree in Local on every frame of every pair (section 4); gone, no reset at bind needed |
| C8 | Chara::Detail::Actor memento +0x12C (fighter +0x17C), the whole battle, Local only | 0x0aefffff on the desktop, 0 under Proton (c5-d / c5-x frame 0) | named by the coverage audit (EMBER_STATE_COVERAGE.md F9, `ember/coverage` 3833342e): the constructor (S 0x8DD8F0) writes +0x170, +0x174, +0x178 and memsets from +0x180 (a 16-aligned array), so +0x17C is alignment padding; the update never writes it | already masked PeersOnly: it is FRaccie's per-machine word `HisWord(0x128)` in HashMasks.cxx, so it never reached a Peers difference; padding no code reads, so the mask is the treatment (as C1), no write needed |
| C9 | Vector contents (Local only until 2026-12-04, the eleventh lab engineer) | the Action holders' RectangleCollision vftable (0x0101F80C desktop, 0x00E2F80C Proton) and heap pointers in 20 of the fighter's, projectile's and coordinators' vectors | the checkpoints never compared the mementos' std::vector elements: a blind spot | contents hashed in Peers (82fca635); the collision masked Both, the pointer vectors' elements PeersOnly (count only); section 9 |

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

**Result, 2026-12-03 evening, the matrix (check4, build ccc445b9; one match per run, `--repeat 3`):**

| Set | Pair | Matches | Frames compared per pair | Verdict |
|---|---|---|---|---|
| items (Cody/Vega v Pac-Man/Cole, ELV/0) | same (two desktop copies at once) | 3 | 7,105 / 7,118 / 7,163 | **EQUAL** every frame |
| items | cross (desktop, Proton) | 3 | 7,037 / 7,047 / 7,063 | **EQUAL** every frame |
| items | laptop (two Proton copies, one unfocused) | 1 | 7,133 | **EQUAL** every frame |
| tekken (Kazuya/Heihachi v Mega Man/Raven, ELV/0) | same | 3 | 10,895 / 10,911 / 10,962 | **EQUAL** every frame |
| tekken | cross | 3 | 10,852 / 10,889 / 10,921 | **EQUAL** every frame |
| tekken | laptop | 1 | 10,737 | **EQUAL** every frame |
| floors (Ryu/Guile v Ken/Dhalsim, MSR/0) | same | 3 | 10,914 / 10,948 / 10,980 | **EQUAL** every frame |
| floors | cross | 3 | 10,900 / 10,902 / 5,263 | **EQUAL** every frame; the third desktop run crashed at about frame 5,263 in GameplayHash's vector contents (BlackOut::Director +0x10 is a std::deque, not a vector: fixed on `ember/game` 5b0c15a0); rerun on the merged build (199ce3ac): same 10,941 and cross 10,839 frames **EQUAL**, no crash |
| projectiles (Ryu/Guile v Ken/Dhalsim, ELV/0) | same | 3 | 11,003 / 11,033 / 10,936 | two **EQUAL**; the third differs in **one frame**, 5,795, in E2 fighter tail only (stream, inputs, clock and every memento equal; equal again from 5,796): open, section 6 |
| projectiles | cross | 3 | 10,899 / 10,912 / 10,921 | **EQUAL** every frame |
| projectiles | laptop | 1 | 10,776 | **EQUAL** every frame |
| projectiles, the 5,795 hunt (check5: entries and dumps of 5,785..5,805) | same 3, laptop 3 | 6 | 10,686 .. 10,950 | **EQUAL** every frame: not reproduced |

The laptop pairs that did not run were refused by the first version of the laptop script's load gate (a 1-minute load
of 15 to 38 from other engineers' jobs); the script now waits up to 30 minutes for room instead. Focus: in each laptop
pair one copy had the focus and the other never did (`focus.txt`). The perturbation pairs: a menu detour before the
Versus (`pre-test2` against `c5-x`, Proton, 10,774 frames: **EQUAL**) and a second and third match in a process that
played one (the items row of section 2: two whole matches **EQUAL**, the third shifted by the clock-timed presses).
Local scope: every pair's Local differences are the PeersOnly words (heap pointers, the fighters' and projectiles'
per-machine words, C8); Vfx::Impl::Container and Vfx::Impl::Actor agree in Local on every frame of every pair (C7 gone).

### The display axis (Kate, 2026-12-03: "test differing resolutions, that was an issue with SF4 and SFV")

Each copy of a pair runs with its own `config.ini` (the rig scripts' `INI=`, in the run's reset copy: never the game
folder or a player's save); the desktop copies stay windowed, the fullscreen side runs on the laptop. Pairs
(`tools/determinism-check.py --list`): `res` 1280x720 against 1920x1080; `aspect` 1280x720 16:9 against 1024x768 4:3;
`wide` 2560x1080 AUTO against 1680x1050 16:10; `vsync` VSync on and a fixed frame rate against off and variable;
`quality` all low (BgDetail LOW, shadows off, motion blur off, no MSAA) against all high (BgDetail HIGH, shadows on,
motion blur on, MSAA 8x); `bg`, `shadows`, `blur`, `msaa` one of those each; `fullscreen` a windowed desktop copy
against a fullscreen laptop copy; `mixed` desktop windowed 1920x1080, VSync on, high, against laptop fullscreen
1280x720 16:9, low. The game takes a windowed size only from the monitor's mode list: on the desktop (3440x1440)
1280x720 becomes 1024x768 and 2560x1080 becomes 2560x1440, so every desktop-against-Proton pair of the matrix was
already 1024x768 4:3 against 1280x720 16:9. The window sizes below are the grab's, in the desktop's 150 % logical
pixels (682x512 = 1024x768); fps is the battle's frames over the time between the bind and the result.

**Finding (build 199ce3ac): BgDetail changed E8.** `quality`, `bg` and `mixed` differed in E8 voice only, from frame 1 on
about 10,400 frames; `shadows`, `blur`, `msaa`, `vsync`, `res`, `wide` and `fullscreen` were EQUAL. Cause (the lab
engineer's, `ember/game` eb6628c6): a voice's stub handle took its serial from one counter shared by every stubbed sound,
so the background detail level's extra stage sounds moved the voices' handles; now one serial per category. Over all
10,957 frames of the `bg` pair every memento class had the same entry and stale counts on both copies: the background
detail adds sounds, not actors or effects the simulation sees. After the fix (4534cea5, check9):

| Set | Pair | Frames | Verdict | Display: fps, window (a / b) |
|---|---|---|---|---|
| floors | aspect | 10,929 | **EQUAL** every frame | fps 59.1, 687x539 client 682x512 / fps 59.1, 687x539 client 682x512 |
| floors | bg | 10,942 | **EQUAL** every frame | fps 59.7, 687x539 client 682x512 / fps 59.3, 687x539 client 682x512 |
| floors | cross | 10,963 | **EQUAL** every frame | fps 57.8, 687x539 client 682x512 / fps 59.8, 1280x720 at 0,0 |
| floors | fullscreen | 10,911 | **EQUAL** every frame | fps 58.8, 687x539 client 682x512 / fps 59.7, 1920x1080 at 0,0 |
| floors | mixed | 10,766 | **EQUAL** every frame | fps 58.8, 1284x747 client 1280x720 / fps 60.0, 1280x720 at 0,0 |
| floors | quality | 11,010 | **EQUAL** every frame | fps 58.9, 687x539 client 682x512 / fps 58.9, 687x539 client 682x512 |
| floors | res | 10,900 | **EQUAL** every frame | fps 60.0, 687x539 client 682x512 / fps 60.0, 1284x747 client 1280x720 |
| floors | same | 10,961 | **EQUAL** every frame | fps 59.9, 687x539 client 682x512 / fps 59.9, 687x539 client 682x512 |
| floors | vsync | 10,972 | **EQUAL** every frame | fps 60.0, 687x539 client 682x512 / fps 59.9, 687x539 client 682x512 |
| floors | wide | 10,943 | **EQUAL** every frame | fps 58.0, 1711x987 client 1706x960 / fps 58.1, 1284x747 client 1280x720 |
| projectiles | aspect | 11,014 | **EQUAL** every frame | fps 59.5, 687x539 client 682x512 / fps 59.5, 687x539 client 682x512 |
| projectiles | bg | 10,939 | **EQUAL** every frame | fps 56.6, 687x539 client 682x512 / fps 56.6, 687x539 client 682x512 |
| projectiles | cross | 10,917 | **EQUAL** every frame | fps 57.7, 687x539 client 682x512 / fps 59.8, 1280x720 at 3,29 |
| projectiles | fullscreen | 10,745 | **EQUAL** every frame | fps 58.9, 687x539 client 682x512 / fps 59.7, 1920x1080 at 0,0 |
| projectiles | mixed | 10,903 | **EQUAL** every frame | fps 58.9, 1284x747 client 1280x720 / fps 59.8, 1280x720 at 0,0 |
| projectiles | quality | 11,026 | **EQUAL** every frame | fps 59.6, 687x539 client 682x512 / fps 59.5, 687x539 client 682x512 |
| projectiles | res | 10,976 | **EQUAL** every frame | fps 59.2, 687x539 client 682x512 / fps 59.2, 1284x747 client 1280x720 |
| projectiles | same | 10,952 | **EQUAL** every frame | fps 60.0, 687x539 client 682x512 / fps 59.9, 687x539 client 682x512 |
| projectiles | vsync | 10,981 | **EQUAL** every frame | fps 59.4, 687x539 client 682x512 / fps 59.3, 687x539 client 682x512 |
| projectiles | wide | 10,906 | **EQUAL** every frame | fps 59.8, 1711x987 client 1706x960 / fps 59.8, 1284x747 client 1280x720 |

BgDetail on the stages with background life (check10: Jurassic Era Research Facility with its animals and the Half Pipe
with its crowd, both two floors, and the Mishima Estate): the verdict and whether every memento class's entry and stale
counts agree on every frame.

| Set | Pair | Frames | Verdict | Display: fps, window (a / b) |
|---|---|---|---|---|
| floors | bg | 10,910 | **EQUAL** every frame | fps 52.7, 687x539 client 682x512 / fps 53.0, 687x539 client 682x512 |
| floors | same | 10,966 | **EQUAL** every frame | fps 50.7, 687x539 client 682x512 / fps 51.0, 687x539 client 682x512 |
| halfpipe | bg | 10,909 | **EQUAL** every frame | fps 57.8, 687x539 client 682x512 / fps 57.8, 687x539 client 682x512 |
| halfpipe | same | 10,917 | **EQUAL** every frame | fps 59.5, 687x539 client 682x512 / fps 59.5, 687x539 client 682x512 |
| jurassic | bg | 10,999 | **EQUAL** every frame | fps 57.0, 687x539 client 682x512 / fps 56.9, 687x539 client 682x512 |
| jurassic | same | 10,906 | **EQUAL** every frame | fps 59.6, 687x539 client 682x512 / fps 59.6, 687x539 client 682x512 |

Every memento class had the same entry and stale counts on both copies on every frame of all three `bg` pairs (MSR
10,910, JUR 10,999, HFP 10,909 frames). The flow logged no floor-change scene request in these battles, so whether a
floor transition happened is not shown by these runs. The floors runs' 51 to 53 fps were the desktop being busy at the
time (the same stage's earlier pairs ran at 59 to 60).

**The Battle::Setting differs by display (not a hashed word).** VersusMode_CreateRequest (S 0x9A9330) writes the
OptionPart::ScreenSettings group (request group 7) with `Display_IsWide` (S 0x7D6FB0): Setting +0xC0 / +0xC4 are -100 /
+100 on a copy that is not wide (the desktop's 1024x768 fallback) and 0 / 0 on a 16:9 one (the `setting: +0xb8` log
line). The pairs where it differed (cross, res, fullscreen, mixed, wide: whole matches) were all Peers-equal, and it reads
as the screen position adjust. Decided (integration, 2026-12-04, with the evidence in EMBER_VERSUS_RE.md's group 7 row):
the two words stay **each machine's own**. Their one reader is the HUD cockpit's bar placement (S 0x84B800); no
simulation reader is in the Steam corpus; forcing them from the room misplaced a 4:3 copy's HUD. VersusLaunch leaves
them as the game wrote them and the Setting comparison skips them (`setting::kOwnScreen`).

**What reads the display or the camera (Steam corpus).** The display singleton (S 0x11D06F8) in the battle: the camera's
update (S 0x8A22D0, from Camera::Detail::Actor::vf1: field of view and projection from the aspect ratio), HUD Cursor and
HUD Comment (S 0x83FC50, 0x843AA0) and the request above. The View director (getter S 0x47F220): Projectile
SuspendState::vf6 (R25's clamp: camera x ± twice the stage width constant; BattlePatches skips it in netplay),
Chara::Detail::Actor::vf2 (S 0x8E3B30: view +0xF0 for a render brightness), the field, Vfx, an item's render matrix, the
HUD and Lua. No fighter movement reads either; the projectile kill bound (AliveState::vf6, S 0x8871D0) and the clamp's
width come from the battle parameters at S 0x11CD128, loaded once at boot from game data.

The desktop grabs (PrintWindow) come out black for some D3D windows, so a desktop window's look is judged from its size
only; the laptop grabs (grim) show the battle (`D:\sfxt-test\det\check9\*-b\shot.png`).

**Result, 2026-12-03, bdafd0fc (all fixes in), check1:**

| Set | Pair | Frames compared | Verdict |
|---|---|---|---|
| projectiles (Ryu/Guile v Ken/Dhalsim, ELV/0) | same (desktop twice) | 10,982 | **EQUAL** on every frame, frame 0 included |
| projectiles | cross (desktop, Proton) | 10,932 | equal on every frame but frame 0: Chara::Detail::Actor (C5) only |
| items, tekken, floors | same and cross | - | not run: the desktop's free commit fell to 16 GB (another process took 17 GB), under the 20 GB floor for a run; the check refused and was stopped |

Before the E9 fix, with the other masks in (937b2d9f): items and tekken desktop pairs (7,124 and 10,873 frames) differed
in E9 only, as projectiles did; with e96aeabe they are EQUAL (the matrix below, check4).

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

- **OPEN: projectiles, frame 5,795, one frame of E2.** One desktop same-machine pair of 36 (check4 projectiles same2)
  differed in E2 fighter tail's Peers hash on frame 5,795 only (during a super's blackout), with inputs, stream, clock
  and every memento equal and frame 5,796 equal again. Six more pairs of the same battle with every entry's hash and
  dumps of 5,785..5,805 did not reproduce it. What settles it: projectiles pairs run with `SFXT_LAB_FRAMES=2` and dumps
  of 5,785..5,805 until it shows again; then `refdiff.py --dumps-a --dumps-b` names the tail word, and the fighter
  constructor and the tail's writers (FighterTail.hxx) say whether it is a word written in that update from stack or
  heap leftovers (a mask with the reason, or a write at its owner).
- **The camera's Peers mask** is proven (section 7: 24 pairs, every frame, floor transitions, supers, Cross Assault,
  tags, a time-over, 4:3 against 16:9, Windows against Proton). **OPEN:** why the ELV desktop-against-Proton pair of
  2026-12-03 (check11 camcross, build a0e0d2ed, the lab build without the product line) had the EmCameras' frustum
  sin/cos bit-equal while every product-line pair has them 1 ULP apart (both start their battles with the same x87 and
  MXCSR words, 99e1bd1b). What settles it: log the x87 control word and MXCSR on the thread that constructs the
  EmCameras (S 0xAF85B0, battle load) and the msvcr100 the game loads (native or Wine's builtin) in both builds; a
  difference there names the owner (the product sidecar or a library it loads changing the loader thread's state, or
  the prefix's DLL override), which matters beyond the camera only if simulation ever calls the runtime's
  transcendental math (it does not, section 7).
- **Setting +0xC0 / +0xC4** (the screen settings group) differ by display aspect: settled, each machine's own (section 4,
  the display axis; EMBER_VERSUS_RE.md group 7): only the HUD's bar placement reads them.
- **For the lab:** Kate's missing sparks (a desktop copy, 2026-12-03): the laptop copy of the same pair drew them and
  both saved the same state, so it was the desktop copy's presentation; the lab's periodic `effects:` line (9f82dfbb)
  now counts live effects, orphans and holds during a battle (reference runs at depth 0: orphans 0 to 4, no pool near
  its 256).
- **Laptop pairs:** the first script version refused runs under the shared laptop's load (15 to 38); it now waits up
  to 30 minutes, so `laptop` pairs at `--repeat 3` are owed for items, tekken and floors.
- **Rematches** are not new lab battles: a rematch-perturbation pair needs the lab to start a record per match (a
  per-match battle index from the flow's MatchRestart), or the presses timed by frame, not by the clock.
- **Merge:** C5's fix (664e80be) stands alone for the integrator; E9's table, the seed audit and the tools follow with
  the branch.

## 7. The camera between processes (build a0e0d2ed: `ember/game` 49598767, the camera saved as E12)

`ember/game` 49598767 saves the battle camera (Camera::Detail::Actor +0x74..+0x128 and its three EmCameras +0x4..+0xE0)
as gap region E12 and hashes it and View::Director's memento in the Local scope only, masked between peers "because each
machine's display aspect feeds the projection". Measured between processes with `tools/camera-diff.py` (every frame's
Local entry hash, `SFXT_LAB_FRAMES=2`, and the words of 29 dumped frames from 0 to 9004), projectiles set:

| Case | Pair | Frames | Camera words that differ |
|---|---|---|---|
| (1) one machine, one setting | same (desktop) | 10,912 | View::Director and the three EmCameras equal on every frame; the camera actor's +0x84..+0x90 and +0xA4..+0xB0, constant all battle |
| (2) desktop against Proton, one size and aspect | camcross (1920x1080 windowed / fullscreen) | 10,920 | View::Director and the EmCameras bit-equal on every frame (0 ULP); the actor's +0xA4 |
| (3) two sizes, one aspect | camres (1920x1080 / 2560x1440) | 10,872 | none, on every frame |
| (4) two aspects | camaspect (Proton fullscreen 1024x768 4:3 / 1920x1080 16:9) | 10,926 | each EmCamera's +0xD4 (aspect ratio: 1.33333 / 1.77778) and +0xD8 (a field of view from it: 0.9036 / 0.6981); the third EmCamera's +0x50 and +0x64 and View::Director's memento +0x50 and +0x64 (the projection's two scale terms: 2.0606 / 1.5455, 2.0607 / 2.7474); the actor's padding |
| (5) graphics quality | quality (low / high) | 10,644 | the actor's +0x84..+0x8C |

So the camera's position, target, distance and easing are the same whatever the display; the display reaches only the
aspect, the field of view derived from it and the projection's scale terms, and the camera actor holds six words its
constructor (S 0x8A2070: +0x78..+0x80, +0x90 (qword), +0xA0, +0xB0 (qword)) never writes, padding before two 16-aligned
vectors with each process's heap leftovers. The Peers mask can be those words only: View::Director memento +0x50..+0x54,
+0x64..+0x68; each EmCamera +0x50..+0x54, +0x64..+0x68, +0xD4..+0xDC; the actor +0x84..+0x90, +0xA4..+0xB0. Every pair
of these was Peers-equal under the whole mask; the narrowed mask is proven below (24 pairs).

**The narrowed mask (2026-12-04).** e0a3e8c0 made the camera's Peers rows the display's words only; 44a71770 added the
EmCameras' unwritten +0x4..+0x10 (the floors camcross pair differed there on every frame from frame 0: the constructor
S 0xAF85B0 stores the vftable at +0x0 and the first 16-aligned matrix from +0x10); `ember/game` c406a4c2 then left all
the camera's unwritten words out of E12 (the actor's state is three regions, each EmCamera's region starts at its
+0x10), so 06aa3b1a dropped the padding rows and re-based the display rows (region offset = object offset - 0x10). With
06aa3b1a: projectiles same (supers, 10,912 frames) EQUAL. The corner profile on MSR/0 (camcross 10,689 and camaspect
10,772 frames, both 2-0, FloorChangeDemo 0) differs in Peers in the three EmCameras only, on every frame from frame 0, at
object +0xCC and +0xD0: cos and sin of 22.5 degrees (half the constructor's 45-degree field of view), 1 ULP apart between
Windows and Wine (5e836c3f / 5f836c3f, 15efc33e / 16efc33e): the frustum's side-plane terms, built by S 0xB5ECA0 with the
C runtime's tan and sqrt and read by the Eva renderer's culling; masked between peers in feaac740. No battle simulation
function calls the runtime's sin, cos, tan, atan, pow, exp or log (only the decor, the field, the camera and Vfx do), and
sqrt is correctly rounded in both runtimes. Both machines start their battles with x87 0x000A001F (24-bit precision,
round to nearest) and MXCSR 0x1FA9 (99e1bd1b logs them).

**Floor transitions.** RoundOver (S 0x835CA0) requests FloorChangeDemo only at the end of a round that does not end the
match, when S 0xBB4FC0 says: the time state's round-end kind (+0x4D8) is not 0, 2 (double KO) or 10, its +0xB0 is set,
and its floor (+0xA8) + 1 is below the stage's floor count (S 0x4FC420). The Setting's stage group is {stage +0xA4,
floor +0xA8, 0, gate +0xB0}; the game's own stage select sets the gate with floor 0 when no floor is chosen, and
VersusLaunch's fill left it 0 (the integrator's finding), so no Ember launch has changed floor yet: every multi-floor
result above is without a transition. `ember/integration` 12206e57 (All floors: `SFXT_FORCE_STAGE=MSR` without a floor) sets the gate; the
proof below runs on it.

**The proof (2026-12-04, build b76c5f0f: `ember/integration` ec34aa7d with All floors, the camera rows 06aa3b1a and
feaac740).** Every pair one match, bot profile as named (`SFXT_LAB_BOT=<profile>,3`), `msr`/`jur`/`hfp` all floors
(floor 0 and the floor-change gate), `projectiles` ELV. Pairs: same (two desktop copies), camcross (desktop 1920x1080
window against a Proton copy), camaspect (Proton fullscreen 1024x768 4:3 against a desktop 16:9 window), camres
(1920x1080 against 2560x1440), quality (all low against all high). How each match ended is the record's result line and
lab/Coverage's scene requests (both copies agree in every row):

| Profile | Set | Pair | Frames | Peers | How the match ended |
|---|---|---|---|---|---|
| corner | msr | same | 11,809 | **EQUAL** every frame | result at 11388, side 0, 2-0; floor changes 1, double KOs 0, draws 0 |
| corner | hfp | camcross | 11,772 | **EQUAL** every frame | result at 11388, side 0, 2-0; floor changes 1, double KOs 0, draws 0 |
| corner | msr | camaspect | 11,879 | **EQUAL** every frame | result at 11388, side 0, 2-0; floor changes 1, double KOs 0, draws 0 |
| corner | jur | camaspect | 11,809 | **EQUAL** every frame | result at 11388, side 0, 2-0; floor changes 1, double KOs 0, draws 0 |
| corner | hfp | camaspect | 11,764 | **EQUAL** every frame | result at 11388, side 0, 2-0; floor changes 1, double KOs 0, draws 0 |
| corner | jur | camcross | 11,838 | **EQUAL** every frame | result at 11388, side 0, 2-0; floor changes 1, double KOs 0, draws 0 |
| corner | jur | same | 11,799 | **EQUAL** every frame | result at 11388, side 0, 2-0; floor changes 1, double KOs 0, draws 0 |
| corner | hfp | same | 11,841 | **EQUAL** every frame | result at 11388, side 0, 2-0; floor changes 1, double KOs 0, draws 0 |
| corner | msr | camcross | 11,805 | **EQUAL** every frame | result at 11388, side 0, 2-0; floor changes 1, double KOs 0, draws 0 |
| supers | msr | same | 7,573 | **EQUAL** every frame | result at 7131, side 1, 0-2; floor changes 1, double KOs 0, draws 0 |
| supers | msr | camaspect | 7,523 | **EQUAL** every frame | result at 7131, side 1, 0-2; floor changes 1, double KOs 0, draws 0 |
| supers | msr | camcross | 7,422 | **EQUAL** every frame | result at 7131, side 1, 0-2; floor changes 1, double KOs 0, draws 0 |
| supers | projectiles | camaspect | 10,147 | **EQUAL** every frame | result at 9744, side 0, 2-1; floor changes 0, double KOs 0, draws 0 |
| supers | msr | quality | 7,557 | **EQUAL** every frame | result at 7131, side 1, 0-2; floor changes 1, double KOs 0, draws 0 |
| supers | projectiles | same | 9,950 | **EQUAL** every frame | result at 9744, side 0, 2-1; floor changes 0, double KOs 0, draws 0 |
| supers | msr | camres | 7,562 | **EQUAL** every frame | result at 7131, side 1, 0-2; floor changes 1, double KOs 0, draws 0 |
| supers | projectiles | quality | 10,158 | **EQUAL** every frame | result at 9744, side 0, 2-1; floor changes 0, double KOs 0, draws 0 |
| supers | projectiles | camres | 10,159 | **EQUAL** every frame | result at 9744, side 0, 2-1; floor changes 0, double KOs 0, draws 0 |
| supers | projectiles | camcross | 10,100 | **EQUAL** every frame | result at 9744, side 0, 2-1; floor changes 0, double KOs 0, draws 0 |
| assault | msr | same | 10,107 | **EQUAL** every frame | result at 9693, side 1, 1-2; floor changes 2, double KOs 0, draws 0 |
| assault | msr | camcross | 10,111 | **EQUAL** every frame | result at 9693, side 1, 1-2; floor changes 2, double KOs 0, draws 0 |
| tags | msr | camcross | 16,452 | **EQUAL** every frame | result at 16042, side 1, 1-2; floor changes 2, double KOs 0, draws 0 |
| standard | msr | camcross | 6,885 | **EQUAL** every frame | result at 6443, side 0, 2-0; floor changes 1, double KOs 0, draws 0 |
| idle | msr | camcross | 13,489 | **EQUAL** every frame | two time-overs (both rounds drawn), MatchDrawDemo, result at 13176: no winner, 0-0; no floor change (no KO) |

Every pair Peers-equal on every frame across floor transitions (FloorChangeDemo 1 or 2 per match), supers (the
supers profile), Cross Assault (assault), tags (tags) and a time-over (idle). Two camcross runs were refused once at
their start ("another game is running": Get-Process left a starting lab copy's path empty; the script now reads it
from CIM) and were rerun (corner2, supers2). The laptop's fullscreen 1920x1080 copies of camcross came out as a
1892x940 tiled window (Hyprland), so camcross compares two 16:9-ish sizes, not one size.

**The rest of the roster (2026-12-04, b76c5f0f, profile standard):** guests (Pac-Man/Mega Man v Toro/Kuro, ELV/0; the
forced request named PCM/MGM vs WHC/BLC) and the Tekken side (Kazuya/Nina v King/Ogre, ELV/0: KAZ/NIN vs KIN/OGR). Cole
and Heihachi are in the items and tekken sets above.

| Set | Pair | Frames | Peers | How the match ended |
|---|---|---|---|---|
| guests | same | 8,611 | **EQUAL** every frame | result at 8159, side 1, 1-2 |
| guests | camcross (desktop, Proton) | 8,587 | **EQUAL** every frame | result at 8159, side 1, 1-2 |
| tekken2 | same | 12,211 | **EQUAL** every frame | result at 11790, side 0, 2-1 |
| tekken2 | camcross (desktop, Proton) | 12,067 | **EQUAL** every frame | result at 11790, side 0, 2-1 |

**The reduced pass on `ember/game` e3c7db3d (2026-12-04, merged as b95b721b: sword trails' EmTraceEngine and visual
cancel requests per frame, E13 the fighters' sound holders).** check_addresses: Steam 187, Community 197, no failures;
43 unit tests. The camera in Peers as section 7 leaves it. E8 and E13 were equal on every frame of every pair; in the
pandora pairs E13's Peers sum took 19 different runs of values held 545 to 752 frames each (Pandora's looping sound),
equal between Windows and Proton and between 4:3 and 16:9: the handles are values the battle gives out the same way
in every process. The laptop rows are two Proton copies at once, one of them unfocused (`--repeat 3`).

| Profile | Set | Pair | Frames | Peers | How the match ended |
|---|---|---|---|---|---|
| corner | msr | same | 11,845 | **EQUAL** every frame | result at 11388, side 0, 2-0; floor changes 1 |
| corner | msr | camaspect | 11,767 | **EQUAL** every frame | result at 11388, side 0, 2-0; floor changes 1 |
| corner | msr | camcross | 11,797 | **EQUAL** every frame | result at 11388, side 0, 2-0; floor changes 1 |
| pandora | msr | camaspect | 12,289 | **EQUAL** every frame | result at 11982, side 0, 2-1; floor changes 1 |
| pandora | msr | camcross | 12,466 | **EQUAL** every frame | result at 11982, side 0, 2-1; floor changes 1 |
| supers | msr | same | 7,568 | **EQUAL** every frame | result at 7131, side 1, 0-2; floor changes 1 |
| supers | msr | camcross | 7,435 | **EQUAL** every frame | result at 7131, side 1, 0-2; floor changes 1 |
| supers | projectiles | camcross | 10,207 | **EQUAL** every frame | result at 9744, side 0, 2-1; floor changes 0 |
| supers | projectiles | camaspect | 10,136 | **EQUAL** every frame | result at 9744, side 0, 2-1; floor changes 0 |
| supers | msr | camaspect | 7,586 | **EQUAL** every frame | result at 7131, side 1, 0-2; floor changes 1 |
| supers | projectiles | same | 10,248 | **EQUAL** every frame | result at 9744, side 0, 2-1; floor changes 0 |
| tags | msr | same | 16,352 | **EQUAL** every frame | result at 16042, side 1, 1-2; floor changes 2 |
| tags | msr | camcross | 16,451 | **EQUAL** every frame | result at 16042, side 1, 1-2; floor changes 2 |
| tags | msr | camaspect | 16,376 | **EQUAL** every frame | result at 16042, side 1, 1-2; floor changes 2 |
| supers | items | laptop | 7,947 | **EQUAL** every frame | result at 7558, side 0, 2-1; floor changes 0 |
| supers | tekken | laptop | 5,115 | **EQUAL** every frame | result at 4735, side 0, 2-0; floor changes 0 |
| supers | floors | laptop | 10,213 | **EQUAL** every frame | result at 9744, side 0, 2-1; floor changes 0 |
| supers | items | laptop | 7,985 | **EQUAL** every frame | result at 7558, side 0, 2-1; floor changes 0 |
| supers | floors | laptop | 10,033 | **EQUAL** every frame | result at 9744, side 0, 2-1; floor changes 0 |
| supers | floors | laptop | 10,091 | **EQUAL** every frame | result at 9744, side 0, 2-1; floor changes 0 |
| supers | tekken | laptop | 5,050 | **EQUAL** every frame | result at 4735, side 0, 2-0; floor changes 0 |
| supers | items | laptop | 7,954 | **EQUAL** every frame | result at 7558, side 0, 2-1; floor changes 0 |
| supers | tekken | laptop | 5,124 | **EQUAL** every frame | result at 4735, side 0, 2-0; floor changes 0 |

**The camera motion's aim (2026-12-11, EMBER-207, fix/b22-desync).** The field's camera desyncs (five matches, all
"View::Director, E12 camera", fighters equal) came with a camera motion running. Its aim: vf15 (S 0x8A0610) starts a
motion towards a point its caller takes on a fighter (actor +0xF0; +0x100 its time, +0x104 its length), and the
motion's first update (S 0x8A09D0) sets the eye (+0xE0) halfway from the shown camera's; S 0x8A0280 then writes both
into the shown EmCamera (+0x64) over the blend of the other two (S 0xAF8070), and View::Director copies its view. A
replay of Psychoblue's 9.5.1 match (format 3, 25,564 frames) played on time matched all 852 checkpoints but 25560 (the
one the match desynced on), the same value in two runs; played with P2's inputs 3 frames late (`SFXT_DEV_REPLAY=<path>,p2:3`:
GGPO's guesses, 2,107 rollbacks) it matched the on-time run to 25530 and differed again at 25560. The frame dumps of the
two runs differ first at frame 25550, where the motion starts, in the aim (+0xE0..+0xF8, 1 to 60 ULP), the shown
EmCamera's view, position and target, and View::Director's view, and nowhere else: every hashed word of both fighters
was equal. The point comes from what no hash reads, the fighters' pose (masked as render state a resimulation does not
reproduce). No simulation code reads the aim or the shown camera (the projectiles' camera clamp is R25's, skipped in
netplay; without R25's site the battle stack refuses netplay, BattleStack.cxx), and the shown camera's position and view
are rebuilt every update from the two source EmCameras, the blend and the aim, so the masks take the aim (E12's
`CameraAim` region, whole), the shown EmCamera's view (+0x10..+0x50) and position and target (+0x90..+0xB0), and
View::Director's view (+0x10..+0x50), in both scopes. The two source EmCameras, the blend, the motion's time and length
and the rest of the actor stay hashed.

## 8. Re-running the reduced cross-machine pass

This is the pass for any new `ember/game` or product-line tip: the final pass on the finished product line runs it
unchanged. It needs no one who wrote this log. One pass takes about 4 hours on a quiet laptop.

**1. Build, on the laptop only.** The desktop compiles nothing. Merge the tip into the branch under test, then copy
the worktree's tracked and untracked-but-not-ignored files into the laptop's determinism tree, which holds the
source in `/mnt/games/sfxt-build-det/sfxt` and the build in `/mnt/games/sfxt-build-det/build` (Ninja, RelWithDebInfo,
`~/sf4/vcpkg` toolchain, `SFXT_EMBER_ROOT=/mnt/games/sfxt-build-game/lib`). Copy changed files only, with fresh
mtimes, and delete any file the branch dropped, or CMake finds stale targets. Then build under the laptop's guard
lock:

```sh
ssh laptop '~/ai/ram-lock run "sfxt det build" -- bash -lc "source ~/sf4/env.sh && ninja -C /mnt/games/sfxt-build-det/build"'
ssh laptop '~/ai/ram-lock run "sfxt det tests" -- bash -lc "source ~/sf4/env.sh && EMBER_WINE_DATA=/mnt/games/sfxt-build-det/wine-tests ctest --test-dir /mnt/games/sfxt-build-det/build --output-on-failure"'
# (the tree's test emulator is ember-wine: each Windows test program runs under Proton)
python -I tools/check_addresses.py      # both exes; any failure stops the pass (Steam 187, Community 197 rows at b95b721b)
```

**2. Install the build on both rigs.** Each rig takes the build from the laptop tree:

```sh
powershell -NoProfile -File C:\Users\Kate\Desktop\sf4\laptop-setup\windows\sfxt-det-run.ps1 install   # D:\sfxt-test\det\ember
ssh laptop '~/sf4/bin/sfxt-det-run.sh install'                                                         # ~/sf4/scratch/sfxt/det/ember
```

The rig scripts are kept in `laptop-setup` (`windows\sfxt-det-run.ps1`, and `linux/sfxt-det-run.sh`, copied to
`~/sf4/bin`). Their headers list every switch. Both rigs reset the game's Documents from `documents-base` before each run.
A run refuses to start while another game is running, though other lab rigs' copies under `D:\sfxt-test` do not count. It
also refuses when the desktop has under 8 GB of free memory. The laptop script waits up to 30 minutes for the load to
drop, and it turns model mode off and back on as needed. A run stops only its own launcher tree.

**3. Run the pass from the desktop worktree** (as run on 2026-12-04, one command after another):

```sh
OUT=D:/sfxt-test/det/<name>
DIAG="--switch SFXT_LAB_FRAMES=2 --switch SFXT_LAB_FRAME_DUMPS=0-1,3000-3001,6000-6001"
python -I -u tools/determinism-check.py --out $OUT/corner  --sets msr --pairs same,camcross,camaspect --seconds 1800 --switch SFXT_LAB_BOT=corner,3  $DIAG
python -I -u tools/determinism-check.py --out $OUT/pandora --sets msr --pairs camcross,camaspect      --seconds 1800 --switch SFXT_LAB_BOT=pandora,3 $DIAG
python -I -u tools/determinism-check.py --out $OUT/supers  --sets msr,projectiles --pairs same,camcross,camaspect --seconds 1800 --switch SFXT_LAB_BOT=supers,3 $DIAG
python -I -u tools/determinism-check.py --out $OUT/tags    --sets msr --pairs same,camcross,camaspect --seconds 1800 --switch SFXT_LAB_BOT=tags,3    $DIAG
python -I -u tools/determinism-check.py --out $OUT/laptop  --sets items,tekken,floors --pairs laptop --repeat 3 --seconds 1800 --switch SFXT_LAB_BOT=supers,3
```

For a release, also run `--sets guests,tekken2 --pairs same,camcross` (the roster). `--list` prints the sets and pairs.
`msr` is the Mishima Estate with all floors, so a non-final KO moves the battle to the next floor. `projectiles` and `items`
include the fireball and item fighters, and E13's projectile voice slots (e933625e) show up in them. The pairs are:

- `same`: two desktop copies at once.
- `camcross`: a desktop copy against a Proton copy, both at 1280x720 windowed.
- `camaspect`: a laptop copy fullscreen at 1024x768 (4:3) against a desktop copy at 1920x1080 (16:9). This covers the OS, the C runtime and the display at once.
- `laptop`: two Proton copies, one of them unfocused.

**4. What "equal" means.** Each pair's line reads `RESULT EQUAL: N frames compared in 1 battle(s) (peers, stream,
clock, ignored)`. In every frame of the battle, the two records agree on:

- the Peers-scope hash of every save part;
- the input stream;
- the battle clock;
- the ignored flags.

The pair also needs, in both logs, the forcing line and `developer launch ... (all floors|fixed)`, `request filled`
and `result final`. Without those it is INCOMPLETE (exit 3), never a pass. Exit 1 means a difference. For a difference,
read the pair's `refdiff` output and the per-entry lines (`SFXT_LAB_FRAMES=2`). Then compare the dumps around the
first differing frame. `tools/camera-diff.py` does this for View::Director and E12. Report the word and the frame;
do not mask it before its owner is found. The last column also gives each run's fps (it should hold 59.5-60.1), its
window grab size and the coverage counts (FloorChangeDemo and others). Check that the floor changes happened where the set
has them.

**5. Where the masks live.** Peers masks are in `src/game/battle/HashMasks.cxx`, each row with its reason. Their
counts are pinned by `tests/game/hash_masks_test.cxx`. The camera rows are View::Director's projection words and
the EmCamera lens's display and CRT sin/cos terms, and in both scopes the camera motion's aim and the shown view that
carries it (section 7). The fighter tail and Motion rows hold per-machine
words. The regions themselves (E1 to E13) are in `src/game/battle/BattleExtras.cxx`, and E9's seeds are in the `SEED`
rows of `src/game/BattleAddresses.inc`. Every run's log ends with a `seeds: ... audits` line, which must say "the table and the scan agree" (0 absent,
0 unlisted). Add a mask only with its reader traced in the corpus. A new mask is a code change with
its own test and a line in this log.

## 9. Vector contents between machines (2026-12-04, the eleventh lab engineer: ad52c1d4, 82fca635)

The mementos' std::vectors (HashMasks `ClassMask::vectors`) were hashed by value in the Local scope only, so no
checkpoint compared their elements. Since 82fca635 they are hashed in both scopes; each vector's element groups
(`HashedVector::elementGroups`) say which element words two machines hold differently. How the words were found, so the
next one can be found the same way:

1. A pair with every element dumped: `SFXT_LAB_FRAMES=2 SFXT_LAB_FRAME_DUMPS=<frames>` on both copies; the `local` dumps
   keep every vector's elements. `tools/vector-contents.py diff A/ref-1-<f>-local.txt B/ref-1-<f>-local.txt` names each
   differing word by class, memento offset of its vector and element offset.
2. With a Peers build, a differing frame in `refdiff.py` names `<class>_vectors`; dump those frames in two laptop lab
   copies of the same battle (`sfxt-lab-run.sh run ... SFXT_SYNCTEST=0 SFXT_LAB_FRAMES=2 SFXT_LAB_FRAME_DUMPS=...` on two
   rigs: minutes, no desktop needed) and diff again.

Found (all heap or image pointers, each equal across a replay in one process): the Action holders' RectangleCollision
vftable (masked Both with the rectangle, see HashMasks.cxx "the holders"); vectors of heap pointers, `Pointers` in the
table: fighter +0x1D2C, +0x1D3C, +0x1D4C, +0x1D6C, +0x1F34, +0x1F44, +0x1F54, +0x2008, +0x205C, +0x206C (567 frames of a
supers battle on its own), +0x2564's 12-byte records' first word; projectile +0x20C, +0x21C, +0x24C, +0x414, +0x424,
+0x4E8; Chara coordinator +0x4, +0x14; Projectile coordinator +0x4. Vectors never seen holding anything were `Unseen`,
hashed by value until a pair showed them; section 10 is what that cost in real matches, and why the holders' lists are
now typed from their constructors instead.

Proof on 82fca635's build (8bb864ff), every pair the whole match, `RESULT EQUAL` (peers, stream, clock, ignored):

| Profile | Set | Pair | Frames | Peers |
|---|---|---|---|---|
| supers | msr | same / camcross / camaspect | 9,742 / 9,741 / 9,753 | **EQUAL** every frame (2 floor changes) |
| supers | projectiles | same / camcross / camaspect | 9,367 / 9,267 / 9,352 | **EQUAL** every frame |
| corner | msr | same / camcross / camaspect | 11,881 / 11,601 / 11,687 | **EQUAL** every frame |
| tags | msr | same / camcross / camaspect | 15,412 / 15,432 / 15,351 | **EQUAL** every frame (a floor change) |
| supers, corner, tags | msr | two laptop copies (lab2, lab3) | 9,835 / 11,876 / 15,595 | **EQUAL** every frame |
| tags 722 | HFP, Rolento/Poison v Law/Bryan, seed f2000722 | two laptop copies | 12,781 | **EQUAL** every frame |

## 10. The field desyncs of 2026-12-04: an `Unseen` holder list (fix/desync-jin)

Five real matches of 0.1.0-beta.1 (`ember/integration` 271036e1, library c9033c8ab) ended "desync" on UWZ, all floors:
JIN/STE v DDL/KAZ twice (checkpoints 12510 and 3240), GUL/STE v DDL/PAU twice (4140, 7650), KIN/BOB v RYU/KAZ once
(7860); RYU/KEN v DDL/KAZ was clean. Logs: `notes/sfxt/field/2026-12-04-desync` (both players'). Each split came right
after an equal checkpoint, mid-fight.

**Cause.** Not the game and not the rollback core: the checkpoint itself. Section 9 typed each memento vector by what
the runs had seen it hold, and the Action holders' category lists that no run had seen filled were `Unseen`, hashed by
value between peers. They are std::vectors of pointers to the holder's own entries (heap addresses, different on every
machine). Steve's moves fill the HitHolder's ninth list (fighter memento +0x1FB4) and Bob's the AttackHolder's sixth
(+0x1D7C); the moment one did, the two machines' checkpoints differed although their games were the same. Ryu, Ken and
the lab's usual teams never fill those lists, which is why section 9's pairs stayed equal.

Evidence, unfixed build, two laptop copies of one battle (`sfxt-det-run.sh`, `SFXT_LAB_FRAMES=2`, then `refdiff.py` and
`vector-contents.py diff` on the dumped frames):

| Pair | Setup | First Peers difference | What differed |
|---|---|---|---|
| d1/d2 | GUL,STE v DDL,PAU, seed bf15c795, standard 11 | frame 2875, 94 frames | Chara::Detail::Actor #1 (Steve) and its vectors only: +0x1FB4's element, 0x1696ED60 v 0x1E3EF140 |
| d3/d4 | KIN,BOB v RYU,KAZ, seed 05e23e04, standard 13 | frame 5722, 38 frames | #1 (Bob): +0x1D7C's element, 0x11E2E188 v 0x1E49F4F8 |

Inputs, stream, clock, the ignored flag and the result were equal in both. The synctest (one process, Local scope) was
green on the same teams at N = 1 and 8/mispredict: the save and restore are whole, only the cross-machine hash was wrong.

**Fix** (4568af21, ddbea614). `Unseen` is gone. HashMasks.cxx builds each holder from its constructor's layout
(`HolderLayout`: AttackHolder C 0x478D00, 0x54-byte entries, 6 lists from +0x9C; HitHolder C 0x478F00, 0x50-byte
entries, 12 lists from +0x98; BodyHolder C 0x479110, 0x34-byte entries, 1 list from +0x14): the entries vector is hashed
by value with the entry masks, every list is `Pointers` (its length between peers, its elements in one process). The
projectile's memento +0x1FC..+0x20C was never a vector: it is the attack holder's +0x8C..+0x9C (counters the constructor
zeroes and the attack flags word), now hashed as the fighter's +0x1D1C..+0x1D2C are. `hash_masks_test`
(`EveryHolderListCountsBetweenPeers`) pins all 19 lists of both classes; the coverage reader evaluates the new form.

Proof, the whole match each (pairs and synctests on 4568af21, the room pair and R2 on ddbea614: the same vectors in the
same order, as `hash_masks_test` pins):

| Check | Setup | Result |
|---|---|---|
| reference pairs (two copies) | d5 GUL,STE v DDL,PAU bf15c795; d6 KIN,BOB v RYU,KAZ 05e23e04; d7 JIN,STE v DDL,KAZ 9d0f5e60 (tags); d8 STE,GUL v DDL,PAU 0462acd6 (throws) | **EQUAL**: 11,411 / 7,034 / 6,664 / 9,720 frames |
| synctest N = 1 | the five field teams and BOB,KIN v STE,GUL, UWZ all floors, 6 runs of 3 battles | 18 battles, 159,604 frames (123,889 fight), 0 mismatches |
| synctest 8, mispredict | the same 18 battles | 159,604 frames, 0 mismatches |
| synctest every frame (a restore before every frame, floor changes included) | the first 6 battles | 54,507 frames, 0 mismatches |
| two-copy room pair (int rig, delay 1) | JIN,STE v DDL,KAZ, UWZ all floors, tags v throws bots, 3 of 99 s | 3 matches and part of a 4th: 1,337 checkpoints, all equal |
| R2, projectiles (their +0x1FC..+0x20C now hashed) | RYU,GUL v KEN,DSM at 8/mispredict, GUL,DSM v RYU,KEN at N = 1, fireballs bots, UWZ, 2 battles each | 14,356 / 14,240 frames, 0 mismatches |

**A second report, not this cause.** A third tester's game 6 (RYU/SGT v GKI/KAZ, DET, seed d6d8c7b1, the process's
sixth battle) split at checkpoint 360, in the intro, with no rollback; his five earlier matches with the same opponent
were clean. No Actor vector holds anything at frames 330, 345 or 360 of that battle, so no list could have split it.
Checked on the fixed build: the same battle in two fresh copies, and battles 1 to 3 of one process (seeds d6d8c7b1,
7510416a, 1347bb23) each against a fresh copy of the same seed, are Peers-equal from frame 0 (dumps byte-equal at
330..360): 6,542 / 6,542 / 13,397 / 12,047 frames. His game data is Complete PC Fix v1.1 (`content=b69bceafc7852572`,
the launcher's "update it to v1.2"); the room gate that closes online play to v1.1 (aa23d833) left with the sidecar's
room (72098a8b) and was not carried to the shell's, so 0.1.0-beta.1 lets v1.1 copies play each other (the bridge
matches build ids, which carry `content=`, so his opponent was on v1.1 too). Still open: the opponent's log and both
players' diagnostics exports are needed to name what differed.

## 11. Pairing two players' desync reports (`tools/desyncpair.py`)

A field desync gives no frame record and no dumps: only the two players' reports. Each report names the parts whose
sums differ at the failing checkpoint, and below the part sums it carries this copy's hashed bytes of those parts
(`src/ember/SfxtDesyncReport.hxx`, `BytesDetail`). The bytes come from the checkpoint's image as the peers' hash read
it (`src/battle/CheckpointImages.hxx`: the latest six checkpoint saves, each with up to 512 KiB of bytes, held only
while a battle runs; the battle's `game: battle over:` line gives the largest save it kept). They use
the lab dump's line form (`src/battle/DumpLines.hxx`) under `# sfxt state dump: frame <checkpoint>, peers`, and a
report keeps at most 96 KiB of them, whole parts only. Four fighters' E2 tails fit.

Both reports of one desync land in one Bugsink issue (their titles match). Save both events as JSON, or take the files
the game spools for the launcher (`desync-reports\*.desync.json` in Ember's settings folder; a lab build sends none), then:

```
python -I tools/desyncpair.py EMBER-203_09e68028.json EMBER-203_6cbde635.json
```

It checks that the two reports are of one match and checkpoint, lines the entries up by part, ordinal and offset, and
prints each differing entry's byte runs with both sides' bytes (`+0x1C40..+0x1C44: 01000000/02000000`). Exit 0: the
bytes agree; 1: some differ; 3: a report has no bytes (gone before the other side's hash came, or the parts were not
compared) or the reports do not pair. Tests: `tools/test_desyncpair.py`, `tests/battle/dump_lines_test.cxx`, and
`tests/ember/SfxtDesyncReportTests.cxx`.

`SFXT_DEV_DESYNC=<frame>:<part>` (`docs/guides/DEV_SWITCHES.md`) proves the chain in the lab. It flips the first hashed
byte of each of the named part's entries in the forcing copy's report, so the pair names exactly `+0x<first>..` of
each entry.
