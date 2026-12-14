# Replays in SFxT Ember

SF4 Ember's Replays screen for SFxT Ember, chiefly so that a player whose game crashed in a match can send us the replay
of that match, and we can play it again to see what the game did. SFV Ember 0.2.0 is the model (`SfvReplays`,
`core/ReplayFile`, `core/ReplayRecorder`, playback through its watcher's path); SFxT records the same things but writes
them as the match is played, because the match this feature exists for is the one that never ends cleanly.

The work comes in three pieces:

| Piece | Delivers | State |
|---|---|---|
| 1 | this design; the file format (`src/battle/ReplayFile`, `ReplayHeader`); the recorder (`src/battle/ReplayRecorder`); the rollback core's final inputs (`src/netplay/InputHistory`); every room match recorded into the data folder (`src/ember/ReplayRecording`, owned by `RoomBattle`) | done |
| 2 | playback of the recorded launch, decisions and inputs | done |
| 3 | Replays screen, controls, input history, frame meter and takeover | done |

## Watching and rendering

Add matches to **Playlist** in the order you want, even from different sets. Move them up or down, remove them, or
clear the list. **Play all** continues when a recording ends. Stop watching ends the run. An unavailable recording
is skipped, not retried forever. The game still returns to its main menu between files; you need not press Next.

Export video plays the recording at normal speed. Choose separate MP4s for individual games (including in-place
rematches) or one MP4 for the playlist. Videos go in the replay folder. Only the selected captions and frame meter
belong in the video. Escape or the controller's View button cancels recording. Ember records the game's own
mix, not the speakers. While recording, SFxT stays quiet on the speakers and switching to another window
doesn't mute the file. Keep the game running and don't minimize it or change display mode. An incomplete
recording can be watched locally but not rendered or shared.

The **Archive** tab is the public replay channel, not the game's native Battle Log. When the SFxT service offers an
archive, Share my replays covers newly recorded, completed games you played, not files you imported, downloaded
or already had before sharing. A linked Discord account is required to share. The recording sent to the archive
omits the room names; only your own side's name goes with your submission. Watching does not publish a copy.

## 1. What a replay is

A room match is fully decided by:

- the **Versus launch** both copies made from the room's match (`game::BattleLaunch`: both teams with costume, colour
  file, palette ids and gems, the stage and its floors, rounds, round time, the BGM rule) and the room's **seed** in it;
- the **frame** of every frame as the machines played it (`netplay::FrameRecord`): the pads the game got (zeros on a
  frame whose inputs it ignores) and the frame's decisions, the intro's skip (`netplay/IntroSkipPrompt.hxx`) and the
  WIN's rematch answer (`netplay/RematchPrompt.hxx`). The decisions are part of the file, not the prompt words they were
  made from: a frame the battle ignores is never rolled back, so a word one machine holds there can be GGPO's guess of
  the other's input, while the decisions are the same on both;
- the build that played them: the exe build, the game data (patch, voices, sim, guests) and the forced Setting fields, all
  of which the room's build id names (`ReadBuildId`), and the rollback state's layout (`GameBattle::BuildId`).

The rollback core is deterministic under these: two machines that play the same launch and inputs reach equal confirmed
checkpoints (`tests/netplay` and `tests/battle` two-session runs, the room runs in `EMBER_NETPLAY_RUNS.md`), and a session
restores and replays any frame faithfully (the synctest). So a replay holds inputs only, no saved state: a playback
launches the same battle and plays the same inputs into it. A later build of Ember plays it too (the copy check
below); where that build plays the battle differently, the checkpoints below show it. The match's confirmed checkpoints go in
the file too (twelve bytes each, every 30 frames), so the playback can prove at each one that it is still on the
recorded match, and say where it parted if it does not.

One file is one battle. A battle that goes on in place (both fighters chose Rematch: docs/design/EMBER_MATCH_FLOW.md
"Rematch in place") keeps recording into the same file: the restarts are in the frames' decisions, exactly as the intro
skip is, so a playback plays the same decisions and posts the same Restart at the same frame. The file's Result records
list the games it holds, in the order they were played (one per game), so the list and a playback can say how many games
the battle had.

## 2. The file

`src/battle/ReplayFile.hxx` is the format's one owner. Extension `.sfxtreplay`; little-endian.
Writers use format 3. The reader also accepts Beta 17's format 1, whose runs end after the pad words:
the intro plays and no rematch decision is made. Format 2's experimental prompt words are not decisions
and cannot be replayed reliably. The copy checks below apply to both supported formats.

```
"SFXTREPL"   magic, 8 bytes
u32 format   3
records      u8 kind, u32 n, n bytes of payload, u32 CRC-32 of kind, n and payload
```

| Kind | Count, place | Payload |
|---|---|---|
| Header (1) | one, first | UTF-8 JSON (`ReplayHeader.cxx`): product, version, build id, exe, game data fingerprint, battle layout, start time, each side's point and partner (roster numbers, for the list's portraits), the room's stage choice and gem rule, and the launch with its seed |
| Session (2) | at most one, before any frame | this copy's side, its input delay, the room's name for each side |
| Frames (3) | any, in order | u32 first frame, u32 runs, each run: u16 frames alike, per machine (P1's, P2's) its two pad words, then u8 decisions (bit 0 the intro's skip, bits 1-2 the WIN's rematch answer). The first starts at frame 0, each goes on where the one before ended |
| Checkpoints (4) | any | u32 n, n of (i32 state frame, u64 peers' hash), in frame order, none past the frames recorded before it |
| Result (5) | one per game, in order | the game's result state frame and confirmed input, the winner (-1 a draw), the rounds won |
| End (6) | at most one, last | how the match ended (`Finished`, `Failed`, `Left`, `Cut`) and why |

Each record is whole on its own, with its own CRC, so the reader needs no index and no trailer: **a file stops being
readable only at the record a crash cut**. `Decode` refuses a file that is not a replay (magic, format, no whole header,
a header that does not read). After the header, the first record that is cut short, damaged or out of order ends the
reading: everything before it is the replay, and `Replay::stopped` says why it stopped. A record kind the reader does
not know is skipped, so a later build may add one without a format bump; a change to a known record bumps `kFormat`.

The header is JSON so a header can be read by eye from the file's first bytes (`more`, a hex view) when a player sends
one, and so that its fields can grow. Its reader is strict: every field present, of its type and range.

Player names are in the Session record only, never in the file name.

**Ended early.** `EndedEarly(replay)`: no End record (the game or the PC stopped while it was recorded) or an End that
is not `Finished` (the other machine left, the state could not be kept, the recording lost frames). Such a replay is
listed with an "ended early" mark and plays to where its frames stop.

A file with a header but no frames still identifies the launch that failed, but cannot be played (section 5).

Sizes: a 99-second three-round match is about 20,000 frames; with held buttons and the frames whose inputs are ignored
as runs it is a few tens of kilobytes.

## 3. Recording: the rollback core's final inputs

`src/netplay/InputHistory` (game-agnostic, in `RollbackSession`'s run):

- `RollbackSession::PlayFrame`, the one path every live and replayed frame takes, notes the frame as the game got it
  (`FrameRecord`: the pads, the intro-skip and the rematch decisions) under its GGPO frame number (`Frame()`); a
  rollback's new play of a frame replaces the old one. A replay's `PlayRecorded` notes the frame it read from the file.
- `RollbackSession::AfterGgpoCalls` confirms the role's `LastConfirmed() + 1` beside the checkpoints, while the session
  is live: a frame is final once played and every machine's input for it is in, which is only known between GGPO calls
  (inside one, a rollback may still play a confirmed frame again), the rule `CheckpointLog` follows.
- A ring of the newest 512 frames, no allocation per frame. A final frame never changes; a frame played out of order
  (already final, past the next, deeper than the ring) is refused and counted. A reader keeps its own place and reads
  final frames by number; one that fell behind the ring reads null and knows it lost frames.
- Kept after Close until the next Start, like the checkpoints, so the match's last frames are read after its session
  closes.

That is the whole hook in the core: no mode, no recorder, no file there. The two-session test (`delay0`, `delay2`) now
also checks that both machines make the same frame final for every frame and that those frames alone play a fresh
battle through every confirmed checkpoint.

`src/battle/ReplayRecorder` writes one recording to a sink:

- `Begin`: the magic, the format and the header record, at once.
- `Session`: the session record.
- `Follow(history, checkpoints)`: reads the frames that became final, writes them in **batches of 30 frames (half a
  second)**, and writes each confirmed checkpoint with the batch that reaches its frame.
- `Result`, then `Finish(end, checkpoints)`: the held frames, the last checkpoints, the End record. A recording whose
  frames stopped early (it fell behind the history, the match outran `kMostFrames`) ends `Cut` whatever the match did.
- A sink that refuses stops the recording; what it took is still a readable file.

So the bytes a recorder has handed over are, at every moment, a valid replay up to its last batch: **a crash loses at
most the last half second of frames**, plus whatever the writer had not written yet (next paragraph).

## 4. The recording in a room match

`src/ember/ReplayRecording`, owned by `RoomBattle` (the library's `Battle` for SFxT, which already follows the match's
every step):

| RoomBattle | Recording |
|---|---|
| `Enter`, the launch armed and Versus entered | `Begin`: a new file `<data folder>\replays\<local time>_<P1 point>-<P2 point>.sfxtreplay` (`_2`... when taken) with the header |
| `OnSessionSynced`, the session started and the runtime noted the sides | `Session`: the side, delay and names. A table of pairs' match (four machines, `EMBER_2V2.md`) is dropped here and leaves no file: the Frames record holds a 1v1's two machines, and 1v1 files stay as they are |
| `Poll`, every tick | `Follow`: the frames and checkpoints made final |
| `Poll`, the result taken | `Result` |
| `Close`, the main menu back after the match's end | `Finish`: the end (`Ending::Kind` to `EndKind`, a failure's reason) and the file closed; a match with no frame recorded (dropped before its battle, a session that never ran) leaves no file |

The data folder is the sidecar's (`instance::DataDir()`: `SFXT_DATA_DIR`, else `%APPDATA%\sfxt`), handed to
`InstallRoomBattles` by the composition root (`Sidecar.cxx`); piece 3's service asks `RoomBattle` for the same folder.

The bytes go to the file in order on a thread of the recording's own (`JobThread`, as the costume pictures' writer):
the game thread only queues them, so a slow disk, an antivirus scan or a redirected AppData folder never holds a battle
frame (the HITCH rule). `WriteFile` puts them in the system's cache, which outlives the process: a crash of the game loses
only the batch being queued and what the thread had not reached, milliseconds. A PC that loses power can lose more;
there is no `FlushFileBuffers` per batch, which would cost a disk round trip twice a second for that case alone.

Files are opened with `CREATE_NEW`, shared for reading (the Replays screen may list a file as it grows) and for delete;
a file the match left empty is deleted through its own handle (`FileDispositionInfo`) as it closes.

### Getting a crashed match's replay to us

1. The recording logs `replay: recording <file>` in `sfxt.log` as the launch is armed, and `replay: <file> closed: ...`
   (or dropped, or stopped) at the end. A crash or problem report carries the tail of `sfxt.log` (the library's
   `platform/ProblemReport`, `LogLimit` 192 KB, plus `sfxt-crash.log`), so **the report names the replay file**, and we
   can ask the player for exactly that file. No change to the report intake or its multipart format: the name travels
   in the log text the report already sends. A match's own lines (checkpoints every half second, the 15 s `net:` lines)
   come to about 8 KB a minute, so the launch's line stays in the tail for some twenty minutes of fighting, but other
   lines (a chatty pad, the lab) can push it out. So while a file is open the crash record names it too:
   `src/sfxt/CrashNote.hxx` holds the open file's path (set and cleared by `ReplayRecording`, a fixed buffer the
   handler reads with no lock or heap), and `CrashRecord` logs `crash: this match's replay, ended early: <path>` after
   its own lines, the last lines of the log, always in the tail.
2. The Replays screen (piece 3) lists the file with its "ended early" mark, and Show in folder opens the folder with it,
   so the player can attach it wherever we talk (Discord, a GitHub issue).
3. `sfxt.log` moves to `sfxt.prev.log` at the next start. The launcher's automatic crash report reads the log of the run
   that crashed before the game starts again; a report the player makes after a restart carries the new run's log, so
   the screen (step 2) is the path there.

**Follow-up (not in these pieces): attach the replay to the crash report.** A crash report about a run that was
recording could carry the open replay as a third kind of part beside the logs and the dump (a match is tens of
kilobytes, far inside `BodyLimit`). That is a change to the report's multipart format and the intake service (a server
deploy), and wants its own privacy line in the report preview (the file holds the room's names for both sides). Worth
it once crash replays are a routine ask; until then the name in the log is enough to ask for the file.

## 5. Playback (piece 2)

A replay plays by re-running its launch and feeding its recorded inputs to the battle under the rollback core, with no
GGPO and no peer. The session is built around **one role per seat** (`RollbackSession.hxx`, "Seats and roles"): the
room's side chooses a typed seat (`netplay::Seat`, `src/netplay/SessionSeat.hxx`: `FighterSeat`, `WatcherSeat`,
`SyncTestSeat`, `ReplaySeat`), and `Start` turns it into the session's role, the one object that owns everything that
differs by seat. A replay is the third role beside the fighter and the watcher.

1. **One frame path.** Every role's live frame goes through `RollbackSession::AdvanceLive`: the role's `Begin`, its
   `Inputs` for the frame, `PlayFrame` (the `InputHistory` note and `game_.Advance(BattleInputs(...))`, the hook of
   section 3, so for every role), then the role's `End`. Nothing of the frame body is per role.
2. **The replay's role** (`RollbackSessionReplay.cxx`, `ReplaySeat{frames, late}`). Opens no backend; the session runs from
   `Start` (there is no peer to wait for). A viewer keeps clean fight states for seeking and hashes the file's
   checkpoints as they are reached. A diagnostic seat keeps its normal per-frame rollback window. Every frame
   played on time is final (`LastConfirmed` is the last one played). After the file's last frame every
   step answers `StepResult::Ended` and plays nothing: the end of the frames is a normal end, not a failure.
   A lab build can play a 1v1's file with one side late (`ReplaySeat::late`, `src/netplay/LateInputs.hxx`,
   `SFXT_DEV_REPLAY`): that side's inputs come n frames late as a GGPO peer's do, the frames after its last input in
   play on GGPO's guess (its last pads held), and each step first loads the first frame a newly arrived input
   contradicts and plays on to the newest again. A checkpoint is confirmed once every input before it is in, so the
   checkpoints compared with the file's are those a fighter's session would have sent: real human inputs through
   real rollbacks, which the synctest's bots and perturbed replays do not give.
3. **The battle side.** `NetplayBattle` arms a replay as it arms a room match (`Arm(seed)`, then
   `StartSession(ReplaySeat)` once its battle has loaded); its phases are unchanged, its result is taken on the frame it
   is played. The replay's WIN is the recording's to hold: `RoomBattle::Holding` (through `NetplayBattle::HoldsWin`)
   stands on the replay seat with the prompt open although no room result exists, so the recorded asking frames reach
   their End and the recorded Restart goes in instead of the battle leaving at the first finished frame. On `Ended` the
   battle leaves (`LeaveReason::ReplayEnded`): a finished match's file holds the outro to the
   battle's end, an ended-early file stops where its frames stop, and the match flow takes the game back to the menu.
   The ending is `Finished` when the result was played, `Left` otherwise.
4. **The copy check.** `replay::Unplayable(replay, here)` refuses before anything is armed, with the reason a player
   reads: other game data, another exe, another battle layout, a file with no frames. The build of Ember is not
   checked: a later Beta plays an earlier one's replays (players asked for it, 2026-12-09), since the header's launch
   names the game's own fighters and stage, and a battle that a later build plays differently shows as checkpoints
   that differ. The viewer reports the first difference; a changed hash scheme can also cause one. The reader
   accepts formats 1 and 3. The header's `copy` (`replay::Copy`: build, exe,
   data, battle) is what `ReplayRecording::ThisCopy` writes, so the same function makes both sides.
5. **The playback** (`src/ember/ReplayPlayback`, owned by `RoomBattle` beside the room's matches on the one
   `NetplayBattle`). `Play(path)` from the main menu with no match on: reads the file (bounded), `Decode`,
   `Unplayable`, then the header's launch through `ArmLaunch` and `EnterVersus` as a room's launch goes (the custom
   colours' palette ids draw with this PC's Customize palette: presentation only), and `Arm(launch.seed)`. Its `Poll`
   starts the session on the file's frames once the battle has loaded, compares each checkpoint the battle confirms
   with the file's own (the first difference is logged once, with its frame and both hashes), and is over once the
   main menu is back. While it plays, `RoomBattle` arms no room match and reports no live session. `Stop()` (Stop
   watching, section 6) makes the battle leave before the file's end (`LeaveReason::ReplayStopped`), only while
   `Stoppable()`: the session plays and the battle has not left (not while its Versus is still being entered). The
   ending is then `Left`, or `Finished` once the result was played, and the playback ends as any other.
6. Pause, step and speed control the replay seat only. Rewind restores the most recent safe state before the target
   and plays recorded inputs in bounded batches. A long seek needs an effect-free fight state still in the native
   rings and HUD history. If none survives (including a change of round), replay the recorded launch instead.
   Practice cannot replace a recording's seek points or publish its own checks as the recording's.
   A 1v1 takeover plays the local pad in place of one side, outside recorded checkpoint comparison. Retry and
   Back replay to the original point. The file is never modified.

Tests (`tests/battle/netplay_battle_test.cxx`, case `replay`, test `SfxtNetplayBattle_replay`): a whole match on the
two-machine harness, recorded on P1 by `ReplayRecorder` from its `InputHistory` as `RoomBattle` records it, decoded,
then played on a fresh fake battle through `NetplayBattle` on a `ReplaySeat` with the controller held down: every
checkpoint equal frame for frame, the same result, the battle leaves on `ReplayEnded` at the file's last frame and the
match ends `Finished`. The same file cut where half its frames are read plays to exactly its cut, alike up to there,
and stops. The whole file stopped a third of the way in leaves on `ReplayStopped` at that frame, alike up to there,
with no session failure and no result, and ends `Left`. The whole file played with P2 3 frames late and with P1 8
frames late rolls back and still meets every checkpoint, result and ending. `replay_file_test.cxx` covers `Unplayable`;
`tests/netplay/late_inputs_test.cxx` covers a late side's guesses and the frames it loads.

## 6. The Replays service and screen (piece 3)

- `SfxtReplays` (`src/ember`), the adapter's `ember::game::Replays`, replacing `NoReplays` in `SfxtGame.cxx`, with
  the shared replay controls, Inputs and Watch with meter. Import reads `*.sfxtreplay`.
- The folder is `src/ember/ReplayFolder`'s: `<data folder>\replays` (`FolderOf`, which the recording writes to too).
  `ArchivePath` is it, so the library's Open replay folder and each row's Show in folder work unchanged.
- The listing: a thread of the service's own (at most every two seconds, any thread asks and reads, `StopListing` joins
  it) runs `FolderListing::List`: every `.sfxtreplay` in the folder (no subfolders), newest first. A file is read and
  decoded again only when its size or time changed. `EntryOf` makes each entry: the date of the launch, each side's
  point fighter as the portrait (`header.teams[side].point`: the roster's id, which is the catalog's), the names from
  the Session record, partners, score, duration and `endedEarly` (`replay::EndedEarly`). Files that are not
  replays are left out. Only a local writer's matching attribution makes a file Played. An imported file alone
  is never proof that this PC played a match.
- The ended-early mark is a field on the library's `platform::replays::ArchivedReplay` (`sfxt/beta17`, "Replays: a
  replay that ended early is marked on its row"): the row's tag "Ended early", and its Show in folder says to send the
  file with a problem report. SF4 and SFV never set it.
- Watch: `Start(Watch)` plays the file through `RoomBattle::Playback()` (section 5) from the main menu out of a room; a
  refusal (the copy check's reason among them) becomes the screen's notice. `Status::logOpens` counts a playback
  started and `returns` one ended; `SfxtShell` closes Ember's menu on the first and opens it on Replays on the second,
  as SF4 Ember's overlay does around the battle log. A replay that played apart from its recording says so in the
  notice.
- View, Start or Esc opens Replay controls without discarding the current speed or pause. Click the timeline
  to land paused. Failed starts and failed sessions return a notice. Select Stop watching
  to leave. During takeover View is reserved for Retry and Back. The shell returns to Replays after the battle.
- The input log treats the recording as one continuous stream because the file does not store round boundaries.
  The frame meter measures the running fighters, never a paused frame twice.
- Keep: `kept.txt` beside the files, the library's notes format (`platform/ReplayNotes.hxx`); the runtime calls
  `MarkKept` and lists again.
- Import: `ImportReplayFile` copies a file that decodes into the folder (an identical file already there counts as
  held; a different one of the same name gets `_2` and on), through the library's own import queue.
- A file being written (the match in progress, or a crash's leftover) lists as ended early until it has an end; the
  recording opens its file shared for reading, so listing never blocks it.
- Old files are never pruned automatically (the player's Keep and delete are the screen's).

Tests: `SfxtShell` (`tests/ember/SfxtReplaysTests.cxx`): entries of whole, cut and torn files; the listing's order,
marks and re-reads; Import's copies and refusals; the product's replay files; menu pause, transport, seeking and
takeover. `SfxtNetplayBattle_replay` for the battle stopped mid-replay.
`SfxtCrashNote` for the crash note. The library's `ReplayScreenText` for the tag.

## Owners

| Module | Owns | Thread |
|---|---|---|
| `src/netplay/InputHistory` | the frames each as it was played, final once confirmed, in a ring | game |
| `src/netplay/RollbackSession` | notes every played frame (`PlayFrame`), confirms between GGPO calls (`AfterGgpoCalls`), `Inputs()`; the replay's role plays a file's frames (`RollbackSessionReplay.cxx`) | game |
| `src/netplay/SessionSeat` | the typed seat (`ReplaySeat` among them) and why one cannot start | pure |
| `src/battle/ReplayFile`, `ReplayHeader` | the format: records, their order, the JSON header, `Decode`, `EndedEarly` | pure |
| `src/battle/ReplayRecorder` | one recording into a sink: batches, checkpoints with their batch, the end | game |
| `src/ember/ReplayRecording` | a room match's file in the data folder, its writer thread, its log lines | game (writes on its thread) |
| `src/ember/ReplayPlayback` | one replay played again: the file read and checked, its launch, its session, the comparison | game |
| `src/ember/ReplayFolder` | the replays folder: bounded reads, each file's entry, the listing and its cache, Keep marks, Import | lister thread / game |
| `src/ember/SfxtReplays` | the library's Replays service: the lister thread, Watch and its status, the published playback | game; listing and input detail requests any thread |
| `src/ember/ReplayLayer`, `ReplayControls` | the controls menu and dock; replay cadence, seeking and takeover | game |
| `src/sfxt/CrashNote` | the open replay's path for the crash record's last line | game writes, crash handler reads |
| `src/ember/RoomBattle` | when each step of the recording happens; the playback beside the room's matches | game |
