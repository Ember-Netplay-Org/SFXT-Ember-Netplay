# A match from Ready to back in the room, with no game menu (M3 W3, as built)

What happens between a room's Ready and the room again, in SFxT Ember, and which code does it. The reverse engineering
behind it is docs/design/EMBER_VERSUS_RE.md (Q1 to Q7, with the corrections the runs below made). The rollback core
(docs/design/EMBER_ROLLBACK_CORE.md) takes this over at one seam, named at the end; since package A3 it plays every room
match (`src/ember/RoomBattle`, `src/battle/NetplayBattle`), and the developer's local battle (`SFXT_LOCAL_MATCH`) that
proved this flow first is gone.

## The pieces

| Module | Owns | Hooks (all in one `game::HookSet`, committed after the sidecar's own Detours transaction) |
|---|---|---|
| `src/game/VersusLaunch` | the typed `BattleLaunch`; one armed launch; the Request it builds; the forced Setting fields | `versus.created` (VersusEvent::Created), `versus.started` (VersusEvent::Started), `versus.deviceSlots` (the device-per-slot list getter) |
| `src/game/MenuFlow` | where the menus are (`Screen`, one owner); entering Versus; leaving a battle; Start's mask; the battle's result | `menu.sceneMgrCtor`, `menu.sceneMgrDtor`, `menu.mainMenuReady`, `menu.flowRow`, `menu.battleUpdateTask`, `menu.pauseOpen` (not run in an Ember battle); calls `SceneMgr::OnMenu` |
| `src/game/GameLog` | the game layer's log sink (the sidecar's log) | |
| `src/sfxt/Match.cxx` | fast boot, the menu pads' update (pad log, Ember's hold, the boot's Start, harness presses), the dialog log and the main menu's ready line; puts the game layer's menu hooks together (`InstallGameMenuHooks`) | the sidecar's own transaction: pad update, title wait, dialog open |
| `src/sfxt/DevLaunch` | the developer's Versus: `SFXT_FORCE_*` as a `BattleLaunch`, armed at every main menu; `command.txt` (`versus`, `leave`) | |
| `src/ember/RoomLaunch` | a room's match data as a `BattleLaunch` (`BattleLaunchFromRoom`): the seam | |
| `src/ember/RoomBattle` | the library's `Battle`: the launch armed, the netplay battle (`src/battle/NetplayBattle`), what the runtime hears | |
| `src/ember/EmberHost` | the game's exit: `ExitProcess` leaves the room and stops the helper | `ExitProcess` (kernel32), in the sidecar's transaction |

Every address is a row of `src/game/BattleAddresses.inc` (groups `versus` and `menu`), checked against both exes by
`python -I tools/check_addresses.py <exe> steam|community`, and again at install: a detour's target must start with its
row's bytes (`HookSet`), and every function a launch calls must too, or launches are refused (`NotInstalled`) and the
build id says `versus-setting/none`.

## One match, in order

1. **Ready.** Both seats ready; the room grants the match. The runtime calls `Battle::Enter` (game thread, outer tick).
2. **The launch.** `RoomBattle::Enter` reads the room's match (`RoomMatchNow`: both picks, the stage choice, the rounds,
   the round time, the seed) and builds the `BattleLaunch` in one function, `BattleLaunchFromRoom`: each team through
   the pick codec (`SfxtPick`), the fighters by their const.lua codes, costumes and colours counted from 0, the stage
   choice `stage * 4 + floor` through the roster. A team or stage the game cannot play is `Rejected` with its reason;
   not at the main menu, `Deferred`. Without the rollback core installed every match is `Rejected(UnsupportedMatch)`.
3. **Armed.** `RoomBattle::Enter` arms it (`game::ArmLaunch`) and asks the main menu for Versus (`game::EnterVersus`;
   refused with a typed `EnterRefusal` unless the main menu takes input and its SceneMgr has a mode listener). The
   player's device is the library's own hand-off: `SfxtInput::MenuDevice` follows the device that last moved Ember's
   menu — its menu keys against the pad's menu buttons, so typing never counts (`MenuNavigation`, `src/sfxt/GameDevices`),
   and while a text field has the keyboard its Enter and arrows do not count either (`MenuNavigationBits`) — else the pad
   pressed last. The module remembers the keyboard the game read a press on across frames without one,
   and adopting a pad forgets it. The library's `Input::AssignToSide` at match binding points menu pad entry 0 — the
   entry the online fight's local read is (`PadIo::ReadLocal` slot 0) — at that device; `ReleaseFromSide` restores the
   entry's pre-binding device and the bind re-applies the remembered one. With no keyboard press to name, the entry
   stays as it is and a `pad:` line says so; the match plays on. Fast boot's boot-time pick gave the entry a pad; the
   launch skips the game's own title press that would have named the player's device.
4. **Into Versus.** On the next pad update (the game thread, before the menus read their pads) MenuFlow calls the main
   menu's `SceneMgr::OnMenu(8, -1, -1)` then `OnMenu(3, 14, 2)`: what the Versus window's confirm calls. The listener
   transits `MainMenu Transit Versus`. No pad press is made and no Versus window is opened (EMBER_VERSUS_RE Q3 and its
   corrections: the black screen is a flow row the map lacks).
5. **No select screens.** `VersusMode Launch Init` takes the stage select's `Next` row instead (VersusLaunch's flow
   redirect): straight to the VS screen.
6. **The Request.** `VersusEvent::Created`: the game's create-request runs with this machine's inputs replaced (the
   device-per-slot list answers {0, 0, 1, 1}, the team mode option reads 0): exactly two player records, one a side.
   Then the four fighters (`charaInit`, `charaCode`, `setChara`; costume and colour + 1), the stage and floor, the
   stage's BGM, every machine-local Setting field forced (the table in `VersusLaunch.cxx`), and the VS screen's list.
7. **The battle starts.** `VersusEvent::Started`: the forced fields once more (the same values), the two player records
   checked (a different count leaves the battle: `LaunchFault`), the Setting logged (`setting:` lines), MenuFlow told
   (`BattleLoading`). The battle copies the Setting; its fighters are seeded from the launch's seed (+0x70).
8. **It runs.** The BattleEvent's UPDATE task ticks: `BattleRunning`. Start is masked on the menu pads (held, pressed,
   repeat) for as long as the battle is Ember's; a pause item chosen anyway is a Leave. Before the mask, a new press
   during IntroDemo or FloorChangeDemo requests a skip for everyone. Without a press the scene plays normally, also
   after an in-place rematch. NetplayBattle binds the battle
   and holds it at its first frame; RoomBattle tells the runtime it has loaded (`NotifyRuntimeBattleLoaded`); once every
   member's has (`OnSessionSynced`) the rollback session starts on the runtime's endpoints and the battle steps.
9. **The result.** The battle's `vf9` reports its end after the win pose. On that UPDATE tick, before the game's own
   check, MenuFlow reads the result from the battle's progress (`vf19`: both team records, rounds won at +0x50) and
   writes 2 (Main Menu) into the pause menu's decided choice (+0x44): the task transits `Terminal` at once and never
   makes the result menu. `BattleFinished`. RoomBattle reported `NotifyRuntimeMatchResult` earlier, when the result was
   taken on a confirmed frame (after the KO). At a table with Instant rematch the WIN is held for the prompt instead
   ("Rematch in place" below), and the room hears the result as a game of the running match.
10. **Back.** VersusMode ends, the main menu is built (`MainMenuLoading`) and takes input (`MainMenu`). RoomBattle
    tells the runtime the match has ended (`NotifyMatchEnded`); the shell, hidden while the match was played, opens
    over the main menu again.

**Leaving early.** `game::RequestLeaveBattle(reason)` (any thread): `Pending` while Versus is being entered, loads or
runs (written at the battle's first or next UPDATE tick), `AlreadyRequested` (the first reason stands),
`AlreadyLeaving`, `NoBattle`. The runtime's `Retire`, `Abort` and `Fail` call it; so does `command.txt`'s `leave`.

**The game's exit.** The game's own Quit (and the end of the process after its window closes) goes through
`ExitProcess`. Its detour leaves the room as Leave room does (the tick runs until the room has heard it, at most two
seconds, on the game thread), stops the helper and writes the settings, then exits.

## What the rollback core calls

| Core (EMBER_ROLLBACK_CORE.md) | This package |
|---|---|
| `ember/RoomBattle`: `Battle::Enter(room match) -> VersusLaunch.Arm(BattleLaunch)` | `sfxte::BattleLaunchFromRoom(RoomMatchNow())`, then `game::ArmLaunch(launch)` and `game::EnterVersus()` |
| `NetplayBattle::Arm(seed)` | the same seed is `BattleLaunch::seed` (Setting +0x70) |
| first `System::Update` of the Versus battle | `game::TakeLaunchedBattle()` is true once for it; `game::CurrentScreen()` is `BattleLoading`, then `BattleRunning` |
| "MenuFlow sees ResultFinal and leaves the battle by its own route" | MenuFlow leaves when the battle reports its end (`vf9`, after the win pose); the core may call `RequestLeaveBattle(ResultFinal)` earlier |
| abort: `MenuFlow::RequestLeaveBattle(reason)` every update until the battle is gone | `game::RequestLeaveBattle(LeaveReason::PeerLost / Aborted)`; repeated calls answer `AlreadyRequested` / `AlreadyLeaving` |
| `SfxtBattleLink`'s `Live`, `Retire`, `Abort`, `Fail`, `GameResult` | `src/ember/RoomBattle.cxx` (the adapter's Battle and the room's side in one class) |
| R31 (Start masked in a netplay battle) | `game::MenuPadsUpdated`, for every Ember battle |

## Verified on the laptop (2026-12-03, before package A3: the local battle stood in for NetplayBattle)

Community v1.2 under Proton, the clang cross build of this branch, rig `~/sf4/scratch/sfxt/m3`. Grabs in
`notes/sfxt/m3-flow-shots` (outside the repository).

1. **A developer launch, one copy, no menu.** RYU (costume 2, colour 2) and Mega Man (a console guest) against KAZ and
   JIN, Mishima Estate floor 2, 1 round of 30 s, `command.txt` `versus`. The log: `OnMenu(8, -1, -1)`, `OnMenu(3,
   14, 2)`, `MainMenu Transit Versus`, `VersusMode Init skips the select screens`, `request filled from the launch`,
   `players per side 1/1`; `setting: +0x00` shows +0x08 = 1 and +0x0C = 0x708 (1800). Grabs: main menu, one faded
   frame, the VS screen, the intros, ROUND FINAL with the timer at 30 (no Versus window, no select screen). At the
   end: the win quote, a fade, the main menu (`VersusBattle Transit Terminal`, `VersusMode Transit Back`); no result
   or rematch menu in a 246-grab burst. The progress gave rounds won 1-0, as the screen showed.
2. **Leaving on request.** `leave` during the intro twice, then during the round (35 s in, timer 17) twice: each time
   `Terminal` and the main menu; the next battle ran to its end. No crash line.
3. **Start.** Start pressed three times mid-round (`press.txt` 4000): no pad entry ever shows it, the timer ran
   23, 19, 16 through it, no pause and no dialog.
4. **Two copies in a private room** (`SFXT_LOCAL_MATCH=1 SFXT_BOT=1`, 1 round of 30 s): both copies started their
   battle from the room's data (same teams, stage, seed) with the shell hidden, played the same battle (bots seeded
   from the seed: both read rounds won 0-1), reported P2's win, came back to the main menu with the shell on the room,
   and the table showed the result; a second match from the same room likewise (2-0). `sfxt-setting-diff.py`: 24
   pointer dwords and **0 value differences** in both matches. (An earlier run with time-seeded bots had different
   results on the two copies; the room disputed and cancelled that game, as it should.)
5. **The game's exit.** Closing copy A's window while seated (the compositor's close reaches the game as WM_CLOSE
   under Proton): `Room: leave asked`, `out of any room, stopped the helper`, then `the game exits (ExitProcess 0 on
   the game thread)`; copy B's chat showed "player1 left the room" and B became the host; no sf4-net.exe left for A.
   The game's own Quit (main menu, out of a room: in a room its menu is locked) went through the ExitProcess detour
   on the game thread and stopped the helper.
6. **The F9 developer pair** (legacy GGPO, direct UDP, `SFXT_DELAY=0`, the developer launch, `command.txt` on both):
   two matches, 180 checksums each, all equal (`sfxt-pair.sh sums`), 0 value differences in the Settings.

The build id: a copy with `language.cfg` JPN builds `e2c44d7d...` (`voice=jpn`) against `04deafa7...`; a join from it
was not completed in the run (its join row stayed unavailable), so the room's refusal itself was not seen.

## Rematch in place

A room whose table has **Instant rematch** on keeps the match open over the WIN: both fighters choose Rematch, and the
next game starts in the same Versus battle, with the fighters, costumes, colours, gems, stage and seat payloads the
battle loaded. No main menu, no relaunch from the room. A Rematch whose pick or payload changed (an Ultra changed on the
prompt, a Random pick) cannot go on in place; it leaves and the room's Ready launches the next game with the new payload,
as before.

### How SF4 Ember does it (the shape this copies)

- **The library decides from the inputs.** `common/RematchInput.hxx`: `ChoiceBit`/`AskingBit` ride in each fighter's raw
  input word (`LocalBits`), and `Decide(p1, p2)` answers `End` once both chose, `Hold` while either is still asked for the
  prompt's ten seconds, `Run` otherwise. `GoesOnInPlace(played, playedPayload, next, nextPayload)` says whether a
  Rematch can keep the battle.
- **The game acts on it inside the simulated frame.** SF4's `fSystem::TakeRematchChoices` (called from
  `SimulateGgpoFrame`) holds the WIN's last wait while a fighter is asked and ends it when both chose; `GetGameMode` then
  answers 4 at `BF__BTL_OVER`, so the game starts the next match in the battle (`requestRoundStart(1)`).
- **The runtime and the prompt.** `Battle::ResultHeld`/`ResultScreenShown` gate `PostMatchPromptDue`; a Rematch pressed
  on the prompt is the parked `Ready`; `NotifyRuntimeMatchResult(..., continued=true)` tells the room the game went on,
  and `GamesPlayedInPlace` counts the games. The shell's post-match prompt (`ui/ApplicationShell__PostMatch.cxx`) is the
  player's UI. Each game of a battle is its own replay (`common/InPlaceReplays.hxx`).

### SFxT's own Rematch

- **The result task.** `VersusMode::BattleEvent`'s UPDATE task (C `0x9A76B0` / S `0x9ABF60`) reads the pause menu's
  decided choice (`PauseMenu::Menu::vf14`, +0x44) first: 0 transits Customize, 1 CharaSelect, 2 Terminal (the main
  menu; `community/funcs/009A/009A76B0.c:38`). Anything else falls through: when the battle reports its end (vf9) the
  task opens the result menu and switches to the result task.
- **Rematch choice 0.** The result task calls the Rematch task (C `0x9A7DC0` / S `0x9AC670`,
  `community/funcs/009A/009A7DC0.c`). It builds a `SystemMessage` named **"Restart"** (`:29`), posts it to the battle
  (`:39`: the battle's vf10), and arms the UPDATE task again (`:53`). The online modes post the same message
  (`NetworkMode::OnlineBattle::BriefingRoom::BattleEvent`, S `0xAD2D60`).
- **What "Restart" does.** The battle is `XG::SFTK::Battle::Detail::System` (`BattleAddresses` system.vtable); its vf10
  (C `0x82BDB0` / S `0x830FA0`) hands the message synchronously to its listeners. The Match Director
  (C `0x8178F0` / S `0x81CAF0`) compares the name with "Restart" (`community/funcs/0081/008178F0.c:132`) and issues a
  **"MatchRestart"** Request (`:141`): the next game starts in the same battle from the same Setting. The `SystemMessage`
  is `{vftable, the name's 16-byte inline buffer, size, capacity}` (0x1C bytes, its constructor C `0x423B70`); its vftable
  is the `objects.systemMessage` row (S `0xE120E0`, C `0xE0D0B0`, RTTI `.?AVSystemMessage@Battle@SFTK@XG@@`).

### In SFxT Ember

1. **The catalog says it can, and the exe has the message.** `ember::Catalog().rematchInPlace` is on
   (`SfxtCatalog.cxx`), so a table offers Instant rematch and the shared post-match prompt and runtime rules apply. The
   offer also needs the Restart message's vftable row: `GameBattle::RestartAvailable()` reads it from the process's
   address table (`objects.systemMessage`), not from a bound battle, and `RoomBattle::Install` asks it once before any
   battle has loaded. Without the row the offer is off (logged once) and the game's own Restart would be refused.
2. **The prompt travels in the input.** `NetplayBattle::LocalPrompt` adds the library's
   `NetplayFacade::LocalRematchPromptBits()` (its `SetPromptSource`) to each frame's `SfxtInput.prompt`, beside the intro's
   skip ask (the app's PadIo is its own pad path); the
   library asks the adapter for the WIN (`ResultHeld`, `ResultScreenShown`), so the bits run from the result's WIN until
   the battle's Restart. SFxT's battle reports its end (System vf9) only after the WIN pose and the outro, on the frame
   it leaves, so `ResultScreenShown` is true from the WIN (or DRAW) screen (the flow's MatchResultDemo or MatchDrawDemo
   request, `InPlaceGames::ResultScreenUp`) until the next game starts: the prompt's asking time runs while the WIN and the
   outro play, and a Rematch both chose posts the Restart on its decision frame, over the WIN, as SF4's goes on from
   its WIN (the first lab pair, 2026-12-07, with the prompt tied to vf9: the bits began on the frame the battle left,
   so it never went on; Beta 18 then posted the Restart only at vf9, so a Rematch both chose still waited out the WIN
   and the outro, 20 s or more, Kate's and Discord's 12-07 testing). After the Restart is
   confirmed, `NetplayBattle` runs again, so the next game's result is taken as the first one's was. The bits are part of the GGPO input, so both machines read the same ones on the same frame;
   `GameInputs` keeps them out of what the game sees.
3. **The decision is the frame's, from both machines' real words.** The WIN's frames are ones the battle ignores, where
   GGPO's guess of the other machine's word can stay stale for the whole WIN, so SFxT does not use the library's
   `Decide` (Hold on either fighter's ask). `netplay::RematchDecision` (`netplay/RematchPrompt.hxx`) decides from both
   words: `End` when every fighter's carries `ChoiceBit`, `Hold` when every one carries a prompt bit, else `Run`. The
   words decide on gate frames only (every 30th frame; the frames between play their gate's decision), and a gate this
   machine's own word carries a prompt bit on plays only once every other machine's input for it has come
   (`netplay/ConfirmedPrompts.hxx`; EMBER_ROLLBACK_CORE.md 4.6). A `Hold` that goes `Run` (a
   fighter off the prompt) is over (`PromptGates::Over`): that gate and every later one decides `Run`, and no machine
   sends its bits again (`NetplayBattle::LocalPrompt`). Over is kept in each gate's entry, read from the gate before it,
   so a rollback's replay of a gate decides it as its words do; only `End` restarts in place, so it lasts for the rest
   of the battle. A frame whose gate is not kept fails the session (`StateLost`) rather than playing `Run`; the input
   delay stays under a gate's 30 frames, and the frames after a Restart that still play its gate's `End` play `Run`
   (`InPlaceGames::RestartDue`). Neither the room's offer nor its
   taken result reaches the decision: both are wall-clock events that come on different frames on the two machines, and
   they act only through the bits each machine's runtime sends (none without a held result). When the decision is `End`
   over the WIN (`InPlaceGames::RestartDue`: the WIN over a counted result, which the Restart takes down, so one per
   WIN), `game/VersusRematch` posts the game's own "Restart" **before that frame's update**, so the MatchRestart Request belongs to the frame: the same on
   both machines and in a rollback's replay of it (no latch that a rollback could leave behind). The next game's result
   counters begin again (`InPlaceGames::Restarted`). No press of one machine's ends the WIN's scenes either: the outro's
   own skip check asks LK (the win quote's confirm, the button the prompt is answered with), which Ember's Start mask
   does not cover, so on frames GGPO plays `game/battle/DemoSkips` answers it "not pressed" (Beta 18's field desyncs,
   EMBER-196, 2026-12-07: one machine's LK ended its outro alone).
4. **The WIN is held, not cut.** `RoomBattle` holds a result the room offers a next game for
   (`RematchInPlaceOffered`) and is the `game::ResultHold` of MenuFlow's UPDATE task: while the prompt holds, the task
   opens no result menu and writes no Terminal, so the game stays on its WIN. The hold is the frames' decision alone
   (`NetplayBattle::HoldsWin`: a live session whose prompt holds), so both machines hold the same frames: `Hold` lasts
   while both fighters are on the prompt; `End` lets the Restart through; `Run` (one fighter off the prompt: the asking
   time over, a decline, a changed pick) leaves for the main menu exactly as before. The restart's edge clears on the
   first frame the battle is no longer finished, so each game of a battle posts its own.
5. **The room hears it right.** The held result goes to the runtime with `NotifyRuntimeMatchResult(..., continued=true,
   game=n)` once the next game starts, and with `continued=false` at the match's end; `GamesPlayedInPlace` counts them,
   and `RematchChoices` are the prompt's last frame. A battle's games are one ordered stream of events
   (`battle/InPlaceGames`): a game's result, then its Restart, then the next game's result, each decided on the timeline
   (a save counts the result, the frame's decision posts the Restart), taken back by a `Load` to before it, and taken
   once `Session().LastConfirmedFrame()` confirms its frame, oldest first and once each. `GameBattle` owns it (`Bind`
   starts it clean), `NetplayBattle` forwards it (`TakeEvent`; its phase is Finished after a result and Running after a
   Restart, so the next game's result is taken too) and `RoomBattle` consumes it in order. So a rollback cannot report a
   game that did not start, and a new room match starts with no continuation of the last one. A watcher's
   battle restarts from the stream's bits and counts each game it saw end (`NotifyRuntimeWatchedGame`).
6. **One replay file per battle.** The recording runs through the restart: the frames keep the decisions they played (replay format
   3), so a playback reaches the same choice and posts the same Restart at the same frame. A playback's WIN is the recording's to
   hold: its frames carry the decisions they played, and `HoldsWin` reads only those, so the recorded asking frames reach
   their End instead of the battle leaving at the first finished frame. The file's
   results list the games it holds, one per game.
7. **Changed payloads leave.** `rematch::GoesOnInPlace` (the library's, in `LocalRematchPromptBits`) sends no bits for a
   Rematch whose pick or seat payload differs from the battle's, so the WIN runs out and the room's Ready launches the
   next game with the new payload — the same rule SF4 Ember uses.

### What is not verified

The Restart's Request is expected to be taken by the same frame's System update (the post is synchronous and the
RequestStrategy is serviced in that update). The post is edge-triggered once per game (`InPlaceGames::RestartDue`, undone
by a load that restores at or before the posting frame), so a lab run's logs should show one "the next game starts at
frame" line per game; a pair that never went on shows none. The edge, its rollback and the confirmed continuation are
covered by the fake battle's tests and `InPlaceGames`' own, the install-time availability and a replay's held WIN by the NetplayBattle ones, a
battle's several games by the replay recorder's, and the two machines' decision over a link slower than the input delay by
`SfxtNetplayRollbackSessionRematch`. Waiting for confirmed inputs costs a link's one-way time less the input delay per
wait. Beta 18 to 21 waited on every prompt frame, which played the intro and the WIN in lockstep, at half speed or less on
most links and under "waiting for opponent" (four players at a table of pairs, Discord 2026-12-10); since Beta 22 only
the gates wait, twice a second (`SfxtNetplayRollbackSessionSlowPrompt`: 300 prompt frames over 100 ms each way).
