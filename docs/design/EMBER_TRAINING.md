# Training in SFxT Ember

SFxT's own Training mode, entered and left by Ember with no game menu, from Ember's Home or from a room's "Wait in
Training", with SFV Ember 0.2.0's Training features as the bar (`notes\sfxt\TRAINING_PARITY.md` in the workspace lists
them one by one). The game's Training battle is played unchanged: its pause menu, dummy settings, gauges, record and
playback, key display and attack data are the game's. Ember adds the way in and out, the room's call, the HUD over the
battle (room line, call banner) and the frame meter.

## Owners

| Module | Owns | Thread |
|---|---|---|
| `src/game/TrainingLaunch` | the typed `TrainingLaunch` (player team, dummy team, stage, floor, device); one armed launch; the select-screen skip (`TrainingMode Init` takes `TrainingStageSelect Next`); TrainingMode's `VersusEvent::Created`: Training's create-request with the device list forced, then the fighters, stage, BGM and VS list | game |
| `src/game/RequestFill` | the game's Request writers both launches use (chara info, code, `setChara`, group begin/commit, stage lookup, stage BGM, the VS screen's character list) and the device-per-slot getter's detour (a forced list while a create-request runs) | game |
| `src/game/MenuFlow` | `MenuEntry::Training` (`OnMenu(8,-1,-1)`, `OnMenu(3,14,4)`): `Screen::EnteringTraining`, then `Screen::Training` once the main menu has gone, until a main menu is built; the menu device (pad entry 0's device) | game |
| `src/game/TrainingBattle` | the Training battle's pause-menu task (C 0x9B41B0 / S 0x9B8A60): which battle runs (a generation per BattleEvent), whether it ticked this frame, a leave request (Menu +0x30 = 2, `Terminal`), the pause's Character Select turned into `Terminal` + a select request | game |
| `src/ember/SfxtTraining` | `ember::game::Training` for the runtime: `Request` (Home: Training select; room: launch at once), `ControlsAvailable`, `ReadPlace`, `SetCall`; the call's `training::LeaveCountdown`; Back to room; the launch built from the picks (`TrainingLaunchFrom`) | game |
| `src/ember/SfxtTrainingHud` | over the Training battle: the room line and the call banner (library `TrainingInRoom` text), the frame meter window | game (overlay frame) |
| `src/ember/SfxtFrameMeter`, `SfxtMeterSample`, `src/game/FighterReader` | the meter: typed reads of each fighter after each Training update, classified into the library's `MeterSample`, fed to the library's `FrameMeter` | game |
| `src/ember/SfxtPickStore` / `SfxtSelectionScreen` | the dummy's team (`Whose::Dummy`) beside the player's, and its picker | game |

Everything runs on the game thread: the sidecar turns the game's render thread off, the overlay draws in the game's
Present.

## A Training session from Home

1. Home's Training row → `commands::Training{Home}` → runtime → `SfxtTraining::Request`: no room, so it asks the shell
   for Training select (`TakeTrainingSelectRequest`).
2. Training select (library page): Fighter (the player's team), Dummy (the dummy's team), Stage, Start.
3. Start → `ShellGame::StartTraining` → `SfxtTraining::Launch(player, dummy, stage)`: `TrainingLaunchFrom` builds the
   typed launch (codes through the roster, costume/colour from 0, custom palettes from the save like a room's pick,
   Random stage rolled), `game::ArmTrainingLaunch`, `game::EnterTraining`.
4. Next pad update: `OnMenu(8,-1,-1)`, `OnMenu(3,14,4)` → `MainMenu Transit Training` → `TrainingMode Init` redirected to
   `TrainingStageSelect Next` → TrainingVersus (VS screen) → `VersusEvent::Created`: create-request with the device list
   `{d, d, -1, -1}` (one human on side 1 with the menu's device; the dummy side is the game's own two CPU records), the
   four fighters, stage, BGM, VS list. The launch is taken.
5. The battle runs as the game's Training. Start opens the game's pause menu. No `BattleDriver` drives it.
6. Leaving: pause "Main Menu" → `Terminal` → main menu → shell opens. Pause "Character Select" → `Terminal` instead, and
   the shell opens on Training select.

## Wait in Training (room)

The library owns the call (`TrainingCall`, `CallOwner`), the room flag (`SetTraining`), the table page's Ready window,
the forfeit. SFxT's part:

```
Request(room)     launch at once (the room's pick, the dummy, the pick's stage)
ControlsAvailable a Training battle's pause task ticked within the last 3 frame ends and it is not leaving
LeaveCountdown    Idle --Follow(the call for this battle)--> Counting (120 frames)
                  Counting --Tick(stepped) reaches 0--> Leave
                  Leave: game::LeaveTraining -> Menu +0x30 = 2 at the next pause task tick -> Terminal -> main menu
                         -> the shell opens on the table (the library's trainingCallSequence)
Go now            the pad's View or Enter sets hurry: the count drops to 1 frame
F10 (in a room)   LeaveNow: the same leave; the shell opens on the room
```

Nothing from Training reaches the match: a room match's Setting is written by `VersusLaunch` from the room alone, and
every machine-local field is forced there; `TrainingLaunch` is never armed when the main menu enters Versus (a Training
launch armed and not taken is dropped when the main menu takes input again). Proof: the `setting:` lines of the copy that
came from Training equal the other copy's (two-copy run, `SFXT_DEV_TRAINING`).

## Addresses (src/game/BattleAddresses.inc, group `training`)

| Row | Steam | Community | What |
|---|---|---|---|
| requestCreate | 0x9B6680 | 0x9B1DD0 | Training's create-request (thiscall on the ModeEvent): Request kind 8, rules +0x00 = 2, timer -2, the dummy side's two CPU records, the saved options into Setting +0x104 |
| created | 0x9B52F0 | 0x9B0A40 | TrainingMode `VersusEvent::Created` (hands ModeEvent +0xD8 to the VS screen) |
| pauseTask | 0x9B8A60 | 0x9B41B0 | the Training battle's pause task: pause menu at BattleEvent +0xA0, decided choice +0x30 (0 T2GC, 1 CharaSelect, 2 Terminal) |
| pauseMenu (VTABLE) | 0xE25014 | 0xE1FFDC | `.?AVMenu@PauseMenu@TrainingMode@SFTK@XG@@` |

## Left to the game's pause menu

Dummy action (stand, crouch, jump, CPU, second controller, record, playback), CPU level, the guard/recovery options,
start vitality and Cross Gauge per side, key display, attack data, Reset (MatchRestart), command list, gem check,
controller settings, Customize.

## Rollback core

Unbound. A Training battle is never a room match: `RoomBattle` arms only room matches, the core's `BattleDriver` is not
registered, `MenuFlow::EmberBattleOn` is false (Start works, no auto-leave).
