# Training in SFxT Ember

SFxT's own Training mode, entered and left by Ember with no game menu, from Ember's Home or from a room's "Wait in
Training", with SFV Ember 0.2.0's Training features as the bar (`notes\sfxt\TRAINING_PARITY.md` in the workspace lists
them one by one, with their state). The game's Training battle is played unchanged: its pause menu, dummy settings,
gauges, record and playback, key display, attack data and Reset are the game's. Ember adds the way in and out, the
room's call, the HUD over the battle (room line, call band) and the frame meter.

## Owners

| Module | Owns | Thread |
|---|---|---|
| `src/game/TrainingMode` | the typed `TrainingLaunch` (player team, dummy team, stage, floors, device); `TrainingArm` (armed, entered when the main menu is free, given up); the mode noted at its constructor; the first step's fill and redirect; `TrainingFollow` over the Training battle's pause task (which battle runs, whether it steps, Ember's leave, the pause menu's Character Select turned into the leave) | game |
| `src/game/RequestFill` | the game's Request writers both launches use (chara info, code, `setChara`, group begin/commit, stage lookup and the stage group with its floors, stage BGM, the VS screen's character list) and the device-per-slot getter's detour (`ForcedDevices`) | game |
| `src/game/MenuFlow` | `MenuEntry::Training` (`OnMenu(8,-1,-1)`, `OnMenu(3,14,4)`): `Screen::EnteringTraining`, then `Screen::Training` until a main menu is built; `MenuDevice` (menu pad entry 0's device) | game |
| `src/game/FighterReader` | each side's point fighter after an update: its state class, its hitstop | game |
| `src/game/BattleDriver` | `SetUpdateWatch`: one reader told after every update detour call | game |
| `src/ember/SfxtTraining` | `ember::game::Training` for the runtime (`Request`, `ControlsAvailable`, `ReadPlace`, `SetCall`); the launch from the stored picks; the call's `training::LeaveCountdown`; Back to room | game |
| `src/ember/RoomLaunch` | `TrainingLaunchFrom`: the picks as a launch, through the same team and stage conversions as a room's match | pure |
| `src/ember/SfxtTrainingHud` | the room line and the call band (the opponent's team named through the library's lineup) | game (overlay) |
| `src/ember/SfxtFrameMeter`, `SfxtMeterSample` | the meter: samples from the reader, an attack's phases told by contact (`MeterFeed`), the library's `FrameMeter` and meter window | game |
| `src/ember/SfxtPickStore`, `SfxtSelectionScreen` | the dummy's team (`Whose::Dummy`, its own looks, never Random, no stage) and its picker | game |

Everything runs on the game thread: the sidecar turns the game's render thread off, the overlay draws in the game's
Present.

## A Training session from Home

1. Home's Training row: `commands::Training{Home}`, the runtime, `SfxtTraining::Request`: no room, so the shell opens
   Training select (`TakeTrainingSelectRequest`).
2. Training select (the library's page): Fighter (the player's team), Dummy (the dummy's team), Stage, Start.
3. Start: `ShellGame::StartTraining`, `TrainingLaunchFrom` (codes through the roster, costume and colour from 0, custom
   palettes from the save as a seat carries them, a Random stage drawn by the catalog on all floors), `ArmTraining`.
4. `TrainingFrame` pumps the arm each frame: once the main menu takes input (the costume pass steps aside for an armed
   launch: `SfxtCostumes`), MenuFlow sends `OnMenu(8,-1,-1)`, `OnMenu(3,14,4)`: `MainMenu Transit Training`.
5. The mode's constructor is hooked: the mode is noted. Its first step, `TrainingMode Launch Init`, is redirected: the
   redirect runs Training's create-request with the device list `{d, d, -1, -1}` (one human on side 1 who tags; the
   game makes the dummy side's two CPU records), writes the four fighters, the stage group (all floors by default), the
   BGM and the VS list, and returns the stage select's `Next` row: `TrainingVersus`, then the battle. No select screen.
   (Letting the chara select state start does not work: its Created handler's Transit Next shows the game's select.
   Filling at `VersusEvent::Created` is too late: the VS screen reads the list as its state is entered.)
6. The battle is the game's Training. Start opens the game's pause menu. No `BattleDriver` drives it.
7. Leaving: pause "Main Menu": `Terminal`, the main menu, the shell. Pause "Character Select": turned into `Terminal`,
   and the shell opens on Training select. Pause "Customize": the game's.

## Wait in Training (room)

The library owns the call (`TrainingCall`, `CallOwner`), the room flag (`SetTraining`), the table page's Ready window and
the forfeit. SFxT's part:

```
Request(room)     arm at once (the room's pick, the dummy, the pick's stage)
ControlsAvailable a Training battle's pause task ticked within the last 3 frame ends and it is not leaving
LeaveCountdown    Idle --Follow(the call for this battle)--> Counting (120 frames)
                  Counting --Tick(stepped) reaches 0--> Leave
                  Leave: game::LeaveTraining -> Menu +0x30 = 2 at the next pause task tick -> Terminal -> main menu
                         -> the shell opens on the table (the library's trainingCallSequence)
Go now            the pad's View or Enter sets hurry: the count drops to 1 frame
F10 (in a room)   LeaveNow: the same leave; the shell opens on the room
```

Nothing from Training reaches the match: a room match's Setting is written by `VersusLaunch` from the room alone, every
machine-local field forced there; a Training launch is taken by the Training mode it entered. Proven on the laptop
(`~/sf4/scratch/sfxt/training/tr-wait.sh`, `SFXT_DEV_TRAINING=room` and `SFXT_DEV_SIT_WHEN=training`): the copy that
waited in Training and the copy that did not logged equal `setting:` lines (0 value differences), and every confirmed
checkpoint of the match was equal (122/122 and 157/157).

## The frame meter

After each update of the Training battle, `FighterReader` reads both points:

- point: a `Chara::Detail::Actor` whose +0x1BCC is set (vf29), side +0x1A90 (vf17);
- state: the current state of its `Chara::Detail::StateMachine` (+0x3690, current at +8) by vftable, 29 classes (group
  `fighterStates`): free, walks, dashes, turns, jump, the guard pose (GuardS/GuardC: proximity), blockstun (Guard), Skill,
  Hit, Blow, Bound, Down, three rises, Sequence (throws), Cross Assault, tag in and out;
- hitstop: the actor's first timer runs (+0x78 expired is 0; a hit sets +0x74 to its hitstop on both fighters).

SFxT exposes no per-frame "attack box out" signal that could be found: the attack holder's flags word (ActionComponent
+0x90 +0x98) is reset to 0xC000 by the holder's vf3 before any read after the update, and its vf2/vf4/vf8 are hit
registration, not box activity; the box vectors the hash names (+0x1C94, +0x1EA0, +0x1FF8) are memento offsets, not
live actor ones (read live they hold small integers). So `MeterFeed` tells an attack's phases by contact: startup until
the first hit or block, the contact frame active, the rest recovery, a combo's next hit active again; a move that ends
without contact is the library's Attack cell. A move's frames are held until it is decided, so no cell is repainted.
Owed: the move's hitbox timeline from its action script (the current action and frame), which would give whiffs and the
true active length.

## Addresses (src/game/BattleAddresses.inc)

| Row | Steam | Community | What |
|---|---|---|---|
| training.requestCreate | 0x9B6680 | 0x9B1DD0 | Training's create-request (thiscall on the mode) |
| training.modeCtor | 0x9B5D20 | 0x9B1470 | the mode's constructor (stdcall, returns the mode) |
| training.pauseTask | 0x9B8A60 | 0x9B41B0 | the battle's pause task: pause menu at BattleEvent +0xA0, decided +0x30 |
| training.pauseMenu | 0xE25014 | 0xE1FFDC | `.?AVMenu@PauseMenu@TrainingMode@SFTK@XG@@` |
| training.modeEvent | 0xE24A74 | 0xE1FA3C | `.?AVModeEvent@TrainingMode@SFTK@XG@@` |
| fighterStates.* | 0xE36AF4.. | 0xE31AC4.. | the 29 state classes' vftables |

`python -I tools/check_addresses.py` passes on both exes.

## Left to the game's pause menu

Dummy action (stand, crouch, jump, CPU, second controller, record, playback), CPU level, the guard and recovery
options, start vitality and Cross Gauge per side, key display, attack data, Reset (MatchRestart), command list, gem
check, controller settings, Customize.

## Rollback core

Unbound. A Training battle is never a room match: `RoomBattle` arms only room matches and its driver runs the game's own
update for any other battle; `MenuFlow::EmberBattleOn` is false (Start works, no auto-leave).
