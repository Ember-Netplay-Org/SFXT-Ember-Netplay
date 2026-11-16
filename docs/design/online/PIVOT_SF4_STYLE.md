# Direction (corrected 2026-11-09, owner)

First focus: **GGPO rollback on the game's built-in online battle hooks**, rollback only.

- The battle runs on the game's online battle and its input director, with the sidecar's director
  override (round reset C 0x823040, mode message C 0x823600) and GGPO replacing the lockstep exchange
  (package SC2, merged; M3 runs: no desync at 0-150 ms one-way after REPLAY).
- Rollback is always on in an online battle: no `SFXT_ONLINE_ROLLBACK` switch, no fallback to the game's
  delay/lockstep netcode. If the rollback session cannot open, the battle does not start and the player is
  told why.
- No forced local Versus path for online play (the earlier reading of "like SF4 Ember" as forced Versus
  screens was wrong): the GGPO-V package is dropped and `fix/CLEAN` (which removed the online hooks) is not
  merged.
- The lobby the player sees should become Ember's own (SF4 Ember style room: seats, picks, ready, winner
  stays, spectators), driving the game's online battle underneath; until then FLOW walks the game's
  online menus automatically. The `fix/ROOM` branch (room model + V2 screens) is kept for that step.
- Reviews: katie-reviewer/katie-adversary at milestones and before a release, not per package.

## Clarified 2026-11-09 (owner)
'Like SF4 Ember' means SF4 Ember's own UI: the main Online Play screen, Public/Private rooms, Settings and the controller interface, in the SFxT red palette, with SF4 Ember's full-width table layout in rooms (not the narrow rectangles the SFxT room drew). The battle stays on the game's online hooks with GGPO (SC2), rollback only; FLOW stays hidden underneath. Focus: rooms and matches with 2, 3 and 4 players (1v1 with a line, and 2v2 with four humans). Spectating later unless the code already exists.

EMBER-UI (2026-11-09): SF4 Ember's shell over SFxT's room is in (BUILD_PLAN "EMBER-UI"), with what the netcode side must provide: the room's pump every frame, a started match as the next online battle and its result back, Ember's screens as a curtain while FLOW walks the game's menus.

ROOM-CONNECT-UX (2026-11-15): the player journey written out — Ember's screens connect the room, the game's own online functionality plays the match — with its gap list and the full versus-vs-online rationale: `ROOM_CONNECT_UX.md`.

## Clarified 2026-11-15 (owner)
'Like SF4 Ember' means the **look**, not the shell: the V2 kit (palette, panels, tags, hint bar, fonts, controller
and keyboard navigation) in SFxT red stays, but the interface is SFxT's own, designed around the game's built-in
online mode. SF4 Ember's `ApplicationShell` (arcade floor, eight tables, Ember ID, tournament bindings) was reused
with hidden rows and a snapshot mapping (EMBER-UI, `ember::SnapshotOf`), and the mismatch shows: SFxT's room is one
table whose members move through the game's own lobby, select and battle — states SF4's shell has no concept of.
The custom interface's design is `ROOM_CONNECT_UX.md` §5; the package is BUILD_PLAN "SFXT-SHELL". The shipped shell
stays until the custom screens reach parity in the lab.
