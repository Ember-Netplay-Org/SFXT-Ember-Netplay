# Ember spectating (SFxT Ember)

How watching a room's game works as built on `ember/spectate`. Watching is SF4 Ember's and SFV Ember's design
(a GGPO spectator per watcher, P1 streaming every confirmed frame); this file says what SFxT Ember adds to the library's
runtime to use it. Section names here are what the source files cite.

## Overview

- **P1 streams.** Of the two fighters only P1 sends to watchers: each watcher is one of GGPO's spectator players in P1's
  session, and GGPO sends it every frame both fighters have confirmed. P2 sends nothing to anyone but P1.
- **A watcher plays that stream.** Its session (a `netplay::WatcherSeat`, played by the session's watcher role) never predicts and never loads: it
  plays the same confirmed inputs P1 played, so it reaches the same states.
- **The room decides who watches.** The room's match gives each member a slot: 0 and 1 fight, every later slot watches.
  A table's watchers and its queue (members waiting for a seat, who sit the game out as watchers) take those slots.
- **The fight is never held by a watcher.** A watcher that does not synchronize in time, or falls too far behind, is dropped;
  its link's events never reach the fight's gate.

Files: `src/netplay/WatcherStreams.*` (P1's side), `src/netplay/RollbackSessionWatch.cxx` (the watcher's side),
`src/ember/RoomWatch.*` (the room's side), `src/ember/RoomBattle.cxx` (the match's life), `src/ember/SfxtVerification.cxx`.

## Who streams

`WatcherStreams` (`src/netplay/WatcherStreams.hxx`) is owned by the session's `Run`, so a `Start` forgets the last
session's. `RollbackSession::StartPeer` adds the watchers after both fighters, on P1 only (`localPlayer == 0`).
`RoomWatch::AddWatchers` builds the list for the session plan: every slot from 2 up whose link came up before the start
(`endpoints.remotePorts[slot]`); one without a link sits this game out (logged) rather than hold the fighters, as SF4's
`StartRuntimeGgpo` has it. P1 also gets the room's sync deadline (`SpectatorSyncDeadlineMs`).

The library's `sf4e::SpectatorPolicy` (`common/SpectatorPolicy.hxx`) decides drops, from GGPO's events and stats:
- initial sync: a watcher not synchronized `SyncDeadlineMs` (5 s) after the first fighter synchronized is dropped, which
  releases GGPO's RUNNING;
- backlog: a watcher with too many unacknowledged frames for too many samples (one sample at `DropQueueFrames` drops at once)
  is dropped.

Each drop or loss is handed over once (`TakeDroppedWatchers`); `RoomBattle` calls `RoomWatch::EndDroppedLinks` every tick on P1,
which ends that slot's link (`EndRuntimeSpectatorStream`), so the watcher's copy gives up at once.

## The watching session

`RollbackSessionWatch.cxx`. `StartWatch` calls `ggpo_start_spectating` with `remotes[0]` (P1's stream, through the room's match
session on the loopback; the plan is `RoomWatch::WatchPlan`). Nothing is told of a delay or of the local player.
`SpectatorStreamWatch` (library) bounds a stream that never runs: if GGPO does not reach RUNNING within
`StreamSyncTimeoutMs`, the session fails with `Failure::PeerLeft`.

A watched frame goes through the same path a fighter's does, `RollbackSession::AdvanceLive`; the difference is the
session's role, the one object the seat chose at `Start` (`WatcherRole` in `RollbackSessionWatch.cxx`, `FighterRole` in
`RollbackSessionFight.cxx`), which also owns the watcher's stream watch, its catch-up totals and its share of GGPO's events:
- before the first frame it saves frame 0, as GGPO does on the fighters before their first input;
- `ggpo_synchronize_input` answers `NOT_SYNCHRONIZED` for a frame P1 has not sent (the step waits) and
  `PREDICTION_THRESHOLD` as a stall; any other refusal means the backlog outgrew GGPO's ring, and the stream is lost
  (`Failure::GgpoRefused`);
- the frame is played as `FramePass::Live`, GGPO is not told about ignored inputs, and after `ggpo_advance_frame` the session
  makes the save itself (`SaveForward`; GGPO's spectator backend saves nothing), into the game's slots in turn, so the game's
  presentation (HUD history, effects ring, sound stubs) runs exactly as on a fighter with no rollback;
- checkpoints are hashed from those saves (`CheckpointLog`) and are confirmed as soon as they are made
  (`LastConfirmedFrame` is the last held frame minus one);
- `LoadFrame` refuses: a watcher has nothing to take back, so a load request from GGPO fails the session.

## Catch-up

P1 never waits for a watcher, so a slow watcher falls behind for good unless it plays faster. After its own frame each step
reads `WatchedBacklog` (`ggpo_get_spectator_backlog`) and plays `SpectatorCatchUp::ExtraFrames(backlog)` more frames in the same
step (library `common/SpectatorCatchUp.hxx`: a reserve of 4 frames, up to 3 extra per step). The extra frames are counted
(`Stats::caughtUp`, `largestBacklog`) and logged when the session closes. GGPO's spectator ring holds about 1,024 frames
(17 s); a backlog past it overwrites unplayed frames and ends the view.

## The room: watchers and the seat queue

The room model (the library's `RoomAuthority`, `session/RoomModel.cxx`) keeps for each table its `spectators`, a
`watchingNext` list and its queue; `BeginMatch` gives the match's participants slots with the two fighters first. A member who
joins the queue (a Queue action with seat -1) waits out the current game as a watcher and is seated by the room's rotation
when it ends. Watch puts a member among the table's spectators and, after the game, in the queue. `RoomWatch::Watches` is
the test for "this copy watches" (`localSlot >= kFighterSlots`).

This copy's seat: `roomwatch::SeatFor` returns one typed seat, a `FighterSeat` (side, delay, the link to the other
fighter, and on P1 the watchers) or a `WatcherSeat` (the link to P1's stream, and the delay the fighters were granted,
`room::WatchedGameDelay`, for the watcher's HUD); nothing when P1 left this watcher out (no stream port), so it watches
the next game. `RoomBattle` keeps the seat for the match (`seat_`), and the session takes it as it is.

A watcher hears only of its own stream: lost before the game's end is known, it loses this game but not its place at the
table (`RoomWatch::NoteStreamLoss` tells the runtime, which leaves the game); after the end is seen or committed, nothing is lost.

**caps.spectators.** The room UI offers Watch and Queue because `SfxtCapabilities` (`src/ember/SfxtGame.cxx`) sets
`caps.spectators = true`; the library gates them on it (`ShellView::canWatch`, `RoomControls`, and the room's Watch/Queue
actions). Without it the room offers neither, and a game this PC would only watch is sat out at once (`SitOutUnwatchableGame`).

The dev harness (`src/ember/DevRoom.cxx`, `SFXT_DEV_ROOM=watcher`, `docs/guides/DEV_SWITCHES.md`) joins as a third copy.
It queues at table 1 during play (seat -1). With `SFXT_DEV_WATCH=watch` it asks to watch as soon as both seats are taken
instead. A late Watch reserves the next game: the harness waits for that game to start before tracking its end, then
queues for the rotation.

## Drain after the result

When the fight ends, P1's session is kept so the watchers receive the last frames. `RoomBattle` calls
`facade::NotifyMatchEnded`; the library, when `SpectatorStreams()` (the session's `ServedWatchers`) is non-zero and the room's
control plane is intact, sets the drain (`SetDrainingSpectators(true)`, with a 10 s deadline) and `RoomBattle` keeps the
session draining (`RollbackSession::DrainWatchers`, the session's `Draining` life: its game is no longer called, its
callbacks touch nothing, and the other fighter leaving is expected). With no watcher left the session closes at once (`ReleaseWatchers`). A watcher plays out its
backlog after P1's link closes.

The room can commit a deciding game's result at the knockout, while all three copies are still playing out the
WIN and outro. This has taken over 1,500 frames at 60 Hz. `SfxtCapabilities` reserves up to 30 seconds for these
scenes on top of the spectator's 15-second close bound. The deadline is set once per finished generation, not
renewed by incoming frames. A closed and drained stream still retires immediately. This does not change P1's
10-second hold after the battle, initial synchronization, or when the fighters can leave.

## Retiring a kept session

`sf4e::NetplayFacade::TickFrame` (library, `sf4e/sf4e__NetplayFacade.cxx`) ends the hold: when `DrainingSpectators()` and
either the 10 s deadline has passed (`s_spectatorDrainUntil`, set in `NotifyMatchEnded`) or `SpectatorStreams()` is 0, it
calls `Retire("deferred_close")` and ends the drain. `FrameLimiter` calls the battle's per-frame hook while the battle is live,
so a kept session is polled until then (`RollbackSession::Poll` keeps GGPO's idle running for its watchers' links).

## Verification by a watcher

`SfxtVerification.cxx`: a watcher sends no checkpoint hashes but compares the fighters' (`BattleHashV2`) with its own
confirmed checkpoints. A fighter's mismatch is logged and ends the fight; a watcher's is a diagnostic only: it logs both
hashes and the view goes on.

## Tests and lab

`tests/netplay/watcher_session_test.cxx` runs two fighters over an impaired link and a watcher over a loopback link:
`watch` (every frame played, no load, every frame saved, checkpoints equal P1's), `drop` (a silent watcher is dropped and the
fight is never held), `late` (a watcher that never comes), `keep` (P1 keeps its session after the other fighter leaves).
The lab's records (`SFXT_LAB_FRAMES`, the coverage line, `SFXT_PRESENT_PROBE`) name a watcher "a watcher", not "P1"
(`netplay::Label` of the seat).
