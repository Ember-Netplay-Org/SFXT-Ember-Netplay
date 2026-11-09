# Pivot: SF4 Ember style (2026-11-09, owner's decision)

The owner wants SFxT Ember to work like SF4 Ember: Ember's own room is the lobby, and a match goes
straight from the room into the battle with rollback. No game online screens (LIVE Battle, Endless
lobby, its sessions) and no game netcode (delay/lockstep). This replaces the "native online flow" of
`SFXT_ONLINE.md` and BUILD_PLAN's M1/M2/M3 as written; the transport, rollback and test work carry over.

## Target

- **Room (Ember).** Host/join by code or the public list, over the bridge (hub/mesh, LAN-direct paths).
  Members sit in seats; each picks point + partner, costume, colour in the room; Ready. Rules on the
  host: rounds, timer, stage, delay policy. Modes like SF4 Ember's room model: 1v1 tables with a line and
  winner stays (or other rotations), spectators, and 2v2 with four humans (seats P1..P4).
- **Match start.** When the playing seats are ready, the host starts; every playing machine forces the
  match into a Versus battle (picks, stage, all human: the forcing in `Match.cxx`), with the Battle::Setting
  from the host, fast boot to the main menu, and the room overlay closed. Spectators run the same forced
  battle as GGPO spectators.
- **Battle.** GGPO only: one GGPO player per playing machine (BUILD_PLAN D3: 4-byte input, 2 x u16 pads,
  a machine owns at most 2 slots), spectators through GGPO's spectator path, the delay from the real
  member RTT (DELAY), aligned start (SKEW), clean end on every member (TEARDOWN), the live desync check.
  No fallback: if the session cannot open, the match does not start and the room says why.
- **After the battle.** Back to the room (result screen handed to the room as before, Rematch/Start
  blocked, the next match from the room); the room applies the rotation (winner stays etc.).

## What carries over

Bridge hub/mesh + impairment + LAN paths; GGPO N-machine session (SC2's setup minus the director
override), DELAY, SKEW, TEARDOWN, HITCH; desync check, REPLAY, SUMS, the lab; fast boot; UNLOCK and the
save/first-start handling; Ember xlive.dll + the launcher import redirect (XLLN gone; it answers the
offline and content calls, so everything stays unlocked); the patch system; Deck install and icons;
V2 red UI kit; e2e harness (two-pc, test PC, verdicts) and the agents/skills.

## What goes

The game's online menus/lobby/sessions as a match path: FLOW, the native-room flows, and in Ember
xlive the session/search/QoS/game-socket parts that only the online flow used (keep what the offline
game and the content calls need; remove the rest or leave it unreachable with a note). The director
override hooks (0x823040/0x823600) and `SFXT_ONLINE_ROLLBACK`. The e2e scenarios for native netcode and
the online flows.

## Rebuild

- **ROOM:** the room model for SFxT (SF4 Ember `RoomModel`/`RoomRules` adapted: tables of 2 or a 4-seat
  table for 2v2; line, rotation, spectators; protocol over the bridge's room lines) and the V2 red room
  screen (UI1's screens reworked: seats P1-P4, picker, ready, rules, public list, member pings).
- **START:** room start -> forced Versus on each playing machine (Match.cxx forcing, Battle::Setting from
  the host), spectators forced too; back to the room at the result.
  It routes `room ` lines to `room::Client::OnLine` before OnlineLobby's Pump drops the lines it does not read (a
  guest's repeated hello depends on it), feeds `OnMembers` a steady ms tick, and reports a session that cannot open as
  `Outcome::Failed` with its reason. Once `overlay::DrawTable` replaces `overlay::Draw`, it deletes the legacy
  `RoomView` adapter (`LegacyTable`, `RoomScreen::Draw(const RoomView&)`), the `ui::` legacy room types it reads
  (`ui::Fighter`, `Pick`, `Seat` with its `place`, `Rules`, `Phase`, `RoomView`, `Action`) and `RoomStages` (about 200 lines).
- **GGPO-V:** the GGPO N-machine session on the forced Versus battle (the offline input path:
  ReadPads/UpdateHook, as the original sidecar did), 2 players first, then 2v2 with 4 machines and
  spectators.
- **CLEAN:** remove the native online path listed above; keep tests green.
- **Tests:** in-process GGPO rows (exist), room model unit tests, e2e two-pc (DEV + test PC): room ->
  forced match -> rollback battle -> back to room -> next match, with the impairment matrix; then 3-4
  members (test PC second instance, the Deck).
