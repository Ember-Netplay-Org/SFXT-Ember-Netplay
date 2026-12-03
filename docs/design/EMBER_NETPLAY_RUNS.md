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
