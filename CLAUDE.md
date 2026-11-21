# SFxT Ember Netplay: notes for Claude

Rollback netplay for Street Fighter X Tekken PC (32-bit). The 1.0 line is a rebuild on the
game's native online flow: Ember's own `xlive.dll` (no XLiveLessNess at runtime) answers the
Games for Windows LIVE calls over Ember rooms and the Iroh bridge, and GGPO replaces the online
battle's lockstep input exchange, for 2 to 4 players and spectators. Plan:
`docs/design/SFXT_ONLINE.md`; specs and the build plan with frozen interfaces:
`docs/design/online/` (BUILD_PLAN.md §2 is binding; changing an interface means updating it).

## Build and test
- `scripts\build.ps1` (x86, vcpkg, Ninja; outputs `out\sfxt\`, the bridge in `out\bridge\release\`).
- `scripts\test.ps1 -Label unit|ggpo|network|script` (ctest + cargo test) once the S0 package is in.
- C++ is x86; the `ember` submodule is the CMake project (SF4 Ember, `SFXT_SOURCE_DIR` hook).
- Use PowerShell for commands (the user's rule). Remote machines: see the skills below.

## Targets
- Game data: the Community "Complete PC Fix" v1.2 (manifest E2, target `fix12`; v1.1 is refused online, owner
  2026-11-21). Its `SFTK.exe` is retail 1.4 `13d70093`, the same as v1.1's (the build is still called "Community
  Fix v1.1"; our older test installs carry `fc1d9604`, the same exe with the XLLN quick-patch bytes on disk).
  Test install: `F:\Games\Street Fighter X Tekken PC Fix v1.2\Street Fighter X Tekken` (never modify it; the v1.1
  one, `F:\Games\Street Fighter X Tekken PC Fix v1.1\Street Fighter X Tekken`, is for refusal tests).
- Must work on Windows and on the Steam Deck (Proton).

## Agents and skills (in `.claude/`)
- `katie-reviewer` then `katie-adversary`: thermo-nuclear review and its refutation; run on every
  package before merge and on the tree before every nightly. Act only on CONFIRMED/PLAUSIBLE.
- `sfxt-re` + skill `sfxt-ida`: headless IDA/Hex-Rays for any game address or layout; every
  address names its build and how it was verified.
- `sfxt-tester` + skills `sfxt-e2e` (this PC), `sfxt-testpc` (fraccie@192.168.0.189),
  `sfxt-deck` (deck@192.168.0.112): real-game runs judged from the logs.
- Skill `sfxt-release`: the nightly flow (PR, merge, nightly branch, CI publish).

## Rules
- Where the game runs (owner, 2026-11-08): single-game tests on the TEST PC (fraccie@192.168.0.189, skill `sfxt-testpc`), not on DEV (this PC, which the owner uses); two-player tests use DEV + the test PC, one game each. DEV game runs only under the desktop lock `D:\sfxt-re\tmp\desktop.lock` and only for 2P tests.
- Never modify a game install; test copies are junctions under `D:\sfxt-re\tmp\` (`E:\GAMES\sfxt-bin\` on the test PC).
- Packages ship Ember's files only, never game files.
- Rollback determinism first: anything inside a simulated frame needs proof (lab, desync check).
- Work packages run in their own worktrees and respect BUILD_PLAN §5 file ownership.
- Crash/problem reports go to Bugsink with PDB symbols for every binary we ship (package CR).
- Commits end with the Co-Authored-By line from the session; no AI attribution in code.
