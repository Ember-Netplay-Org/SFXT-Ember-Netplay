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
