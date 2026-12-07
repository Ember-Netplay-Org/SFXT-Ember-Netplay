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
| `src/game/MenuFlow` | where the menus are (`Screen`, one owner); entering Versus; leaving a battle; Start's mask; the battle's result | `menu.sceneMgrCtor`, `menu.sceneMgrDtor`, `menu.mainMenuReady`, `menu.flowRow`, `menu.battleUpdateTask`; calls `SceneMgr::OnMenu` |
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
   repeat) for as long as the battle is Ember's; a pause item chosen anyway is a Leave. NetplayBattle binds the battle
   and holds it at its first frame; RoomBattle tells the runtime it has loaded (`NotifyRuntimeBattleLoaded`); once every
   member's has (`OnSessionSynced`) the rollback session starts on the runtime's endpoints and the battle steps.
9. **The result.** The battle's `vf9` reports its end after the win pose. On that UPDATE tick, before the game's own
   check, MenuFlow reads the result from the battle's progress (`vf19`: both team records, rounds won at +0x50) and
   writes 2 (Main Menu) into the pause menu's decided choice (+0x44): the task transits `Terminal` at once and never
   makes the result menu. `BattleFinished`. RoomBattle reported `NotifyRuntimeMatchResult` earlier, when the result was
   taken on a confirmed frame (after the KO).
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
