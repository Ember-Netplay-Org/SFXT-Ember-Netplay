# Training in SFxT Ember

SFxT's own Training mode, entered and left by Ember with no game menu, from Ember's Home or from a room's "Wait in
Training", with SFV Ember 0.2.0's Training features as the bar (`notes\sfxt\TRAINING_PARITY.md` in the workspace lists
them one by one, with their state). The game's Training battle is played unchanged: its pause menu, dummy settings,
gauges, its own one-slot record and playback, key display, attack data and Reset are the game's. Ember adds the way in
and out, the room's call (the library's follower and HUD), the frame meter from each move's hitbox timeline, and Ember's
lab (eight recording slots, the dummy's reply, the input history, the meter's options), as SFV Ember adds them to SFV's.

## Owners

| Module | Owns | Thread |
|---|---|---|
| `src/game/TrainingMode` | the typed `TrainingLaunch` (player team, dummy team, stage, floors, device, `DummyAction`); `TrainingArm`, one state (waiting for the main menu and its entry, bound to the mode the entry made, handed over, given up); the first step's redirect (a pure lookup) and its fill (MenuFlow's taken event); `TrainingFollow` over the Training battle's pause task (which battle runs, whether it steps, Ember's leave, the pause menu's Character Select turned into the leave) | game |
| `src/game/Setting` | the Setting's layout, its one owner: Versus's fields, the stage group, the player records' control, Training's options | pure |
| `src/game/TrainingPads` | the director's pad words each frame after the game's last writer (`training.padsPlayback`), for the lab; the live Setting (System +0x0C), the sides' pad slots, a player record's control | game |
| `src/game/RequestFill` | the game's Request writers both launches use (chara info, code, `setChara`, group begin/commit, stage lookup and the stage group with its floors, stage BGM, the VS screen's character list), in the one path both take after their create-request (`RequestMade`, `WriteCast`, then their own fields, then the VS list), the check of what they cast (`CheckCast<Refusal>`: `ValidTeams`, `ValidStage`) and the device-per-slot getter's detour (`ForcedDevices`) | game |
| `src/game/MenuFlow` | `MenuEntry::Training` (`OnMenu(8,-1,-1)`, `OnMenu(3,14,4)`): `Screen::EnteringTraining`, then `Screen::Training` until a main menu is built; `MenuDevice` (menu pad entry 0's device) | game |
| `src/game/FighterReader` | each side's point fighter after an update: its side (chara index), facing, state class, hitstop and its move's hitbox timeline (`ActionFrame`, `ReadActionScript`); the projectiles alive, each with its owner's chara index | game |
| `src/game/BattleDriver` | `SetUpdateWatch`: one reader told after every update detour call | game |
| `src/ember/SfxtTraining` | `ember::game::Training` for the runtime (`Request`, `ControlsAvailable`, `ReadPlace`, `SetCall`); the launch from the stored picks and the dummy's action setting; the battle followed for the call by the library's `training::CallFollower`; Back to room; what the shell is asked to open (`TakeTrainingShellOpen`: Training select or the room) | game |
| `src/ember/RoomLaunch` | `TrainingLaunchFrom`: the picks as a launch, through the same team and stage conversions as a room's match | pure |
| `src/ember/SfxtTrainingLayer` | Training's layer of the overlay, the one module the shell asks at its seams: F10's owner in a room's Training, go now's View (pad update) and Enter (window procedure), the lab's chord and controls holding the pads, and one frame over the battle (the lab through `SfxtTrainingHost`, then the library's room line and call band, `ui::TrainingCallHud`) | game (overlay) |
| `src/ember/SfxtTrainingBattle` | one Training battle as Ember follows it, one object per battle generation (`TrainingFollow`'s): the meter (`MeterFeed`, the library's `FrameMeter`, the meter's log), the hitbox view of the last update, the lab's hold on the battle (`TrainingLab`); made at the battle's first update, ended explicitly (`Leave` while it still updates, `Drop` when another runs) | game |
| `src/ember/SfxtMeterSample` | the meter's samples from the reader, an attack's phases from its hitbox timeline, a projectile credited to its owner alone (`MeterFeed`) | pure |
| `src/ember/SfxtTrainingLab` | the lab on the game's side, as SFV Ember's `SfvTrainingLab`: `TrainingLab`, one battle's hold (the library's session, dummy control and reply over `TrainingPads`), and what outlives a battle (the dummy teams' slots, the reply's plan, the controls' channel) | game |
| `src/ember/SfxtTrainingHost` | the lab on the overlay's side, as `SfvTrainingHost`: F5 (HUD), F6 (controls), F7 Record, F8 Play, F10 Back to room, the pad's chord, the library's pages and HUD | game (overlay) |
| `src/ember/SfxtHitboxes` | the hitbox viewer's frame: the reader's boxes (a projectile's as its owner's side's) through View::Director's camera, as the library's overlay takes them (`HitboxesOf`); the battle keeps it, `DrawTrainingBoxes` draws it | pure |
| `src/ember/DevTraining` | the developer's Training switches (`SFXT_DEV_TRAINING=home|select`, `_DUMMY`, `SFXT_DEV_LAB`, `SFXT_DEV_HITBOXES`) | game |
| `src/ember/SfxtPickStore`, `SfxtSelectionScreen` | the dummy's team (`Whose::Dummy`, its own looks; `RulesOf`: never Random, no stage) and its `PickScreen` (the player's picker is `SfxtPicker`: the player's seams and the player's `PickScreen`); every read and write of the store names whose pick | game |

Everything runs on the game thread: the sidecar turns the game's render thread off, the overlay draws in the game's
Present.

## A Training session from Home

1. Home's Training row: `commands::Training{Home}`, the runtime, `SfxtTraining::Request`: no room, so the shell opens
   Training select (`TakeTrainingShellOpen`).
2. Training select (the library's page): Fighter (the player's team), Dummy (the dummy's team), Stage, Start.
3. Start: `ShellGame::StartTraining`, `TrainingLaunchFrom` (codes through the roster, costume and colour from 0, custom
   palettes from the save as a seat carries them, a Random stage drawn by the catalog on all floors), `ArmTraining`.
4. `TrainingFrame` pumps the arm each frame: once the main menu takes input (the costume pass steps aside for an armed
   launch: `SfxtCostumes`), MenuFlow sends `OnMenu(8,-1,-1)`, `OnMenu(3,14,4)`: `MainMenu Transit Training`.
5. The mode's constructor is hooked: the armed launch binds to the mode (`TrainingArm`: waiting, bound, filled). Its
   first step, `TrainingMode Launch Init`, is redirected: MenuFlow's row lookup answers the stage select's `Next` row
   while the launch is bound or filled (a pure lookup, as often as the game asks), and on the row taken (MenuFlow's
   `taken` event) the bound launch is filled once: Training's create-request with the device list `{d, d, -1, -1}` (one human on side 1 who tags; the
   game makes the dummy side's two CPU records), writes the four fighters, the stage group (all floors by default), the
   BGM and the VS list, and returns the stage select's `Next` row: `TrainingVersus`, then the battle. No select screen.
   (Letting the chara select state start does not work: its Created handler's Transit Next shows the game's select.
   Filling at `VersusEvent::Created` is too late: the VS screen reads the list as its state is entered.)
6. The battle is the game's Training. Start opens the game's pause menu. No `BattleDriver` drives it. The battle goes on
   updating under the pause menu, so whether it steps is read with the menu: the pause menu's +0x14 is set while it is open
   (Battle::Menu vf6 S 0x80D2F0 draws a menu while it is; run pz1 on training-2: 0, 1 with the menu up, 0 once Back closed
   it), and an update with it set is no step (`TrainingFollow::PauseTask`): the lab's HUD, the meter and the hitboxes are
   not drawn over the pause menu, the call's count waits for it to close, and those updates are held ones, no frames of the
   fight: nothing is read, measured or played, the lab only takes its controls' commands (`TrainingBattle::Held`; the meter
   counted them before: a hadouken paused in its startup measured 174 frames of startup, run pz2).
7. Leaving: pause "Main Menu": `Terminal`, the main menu, the shell. Pause "Character Select": turned into `Terminal`,
   and the shell opens on Training select. Pause "Customize": the game's.

## Wait in Training (room)

The library owns the call (`TrainingCall`, `CallOwner`), the room flag (`SetTraining`), the table page's Ready window, the
forfeit, and, for a game whose Training is its own mode, the follower (`training::CallFollower`), the room line and band
(`ui::TrainingCallHud`) and go now's View (`input::GoNowPad`). SFxT's part:

```
Request(room)     arm at once (the room's pick, the dummy, the pick's stage)
ControlsAvailable a Training battle's pause task ticked within the last 3 frame ends and it is not leaving
CallFollower      each frame (TrainingFrame): the battle {running, generation, stepped} and the call: Counting
                  (120 frames, its last waiting for a step) -> game::LeaveTraining -> Menu +0x30 = 2 at the next pause
                  task tick -> Terminal -> main menu -> the shell opens on the table (the library's trainingCallSequence)
Go now            the pad's View (GoNowPad: the pads are held until View is released, so the game, whose Training resets
                  the position with View, never sees it) or Enter (GoNowKey) sets hurry: the count drops to 1 frame
F10 (in a room)   ReturnToRoom: the same leave; the shell opens on the room
HUD               the room line at 23 % of the height (under the life bars, timer and partner portraits), the band at 40 %
```

Nothing from Training reaches the match: a room match's Setting is written by `VersusLaunch` from the room alone, every
machine-local field forced there; a Training launch is taken by the Training mode it entered. Proven on the laptop
(`~/sf4/scratch/sfxt/training/tr-wait.sh`, `SFXT_DEV_TRAINING=room` and `SFXT_DEV_SIT_WHEN=training`): the copy that
waited in Training and the copy that did not logged equal `setting:` lines (0 value differences), and every confirmed
checkpoint of the match was equal (122/122 and 157/157).

## The frame meter

After each update of the Training battle, `FighterReader` reads both points:

- point: a `Chara::Detail::Actor` whose +0x1BCC is set (vf29); its side from its chara index +0x1C30 (vf15: the Setting's
  chara record, side * 2 + member); its facing +0x1A90 (vf17: 1 faces left; S 0x8D54A0 writes it as the turn states
  turn the fighter). The first meter read +0x1A90 as the side, which swapped the sides once they crossed;
- state: the current state of its `Chara::Detail::StateMachine` (+0x3690, current at +8) by vftable, 29 classes (group
  `fighterStates`): free, walks, dashes, turns, jump, the guard pose (GuardS/GuardC: proximity), blockstun (Guard), Skill,
  Hit, Blow, Bound, Down, three rises, Sequence (throws), Cross Assault, tag in and out;
- hitstop: the actor's first timer runs (+0x78 expired is 0; a hit sets +0x74 to its hitstop on both fighters);
- its move's hitbox timeline: its ActionComponent (the component getter, once per fighter per battle) +0x580 is the
  action engine (Action::Component vf85, S 0x4794B0), whose state is at engine +4 (Action::Component vf5, S 0x80B570):
  the script +0x18, its number +0x2C, its frame +0x30 (16.16), the header's phases +0x3C/+0x40/+0x44 and flags +0x4C
  (S 0x809210). The script (S 0x809710, the interpreter; S 0x4784B0): an int16 header {h0, h1, interrupt, total}, the
  command groups' count +0x18 and offset +0x1C; a group of 12 bytes {int8 type, int16 count, offset to its frame ranges,
  offset to its records}; a command runs on start <= frame < end. Type 7 is the attack box (48-byte records, S 0x808FD0),
  type 8 the hurtbox, 9 the push box. A record of kind 4 (+0x1C) is no attack: the hit count skips it (AttackHolder vf2)
  and so does the game's own "this move attacks" scan (S 0x8EB410);
- the projectiles: every ACTIVE `Projectile::Detail::Actor` whose action component plays a script. The battle keeps them
  pooled (four per fighter's Manager) and one keeps its script after it has gone, so only the active ones are read: +0x124,
  which the projectile's vf22 returns (S 0x498600), set as it starts (vf24 S 0xB55070) and cleared as it ends (S 0xB54F70,
  from its DeadState's update S 0x8873C0 and from the Manager taking it back, vf18 S 0x888500); before training-2's second
  pass a gone projectile's boxes stayed drawn where it ended. A projectile comes out when an actor is new (back from the
  pool) or its script starts again (run t26: nine hadoukens in a row, each 13 startup, 1 active, 33 recovery). Its owner is the chara index at +0xB4: the
  projectile's vf15 returns it (S 0x57BED0, where the fighter's vf15 returns its chara index +0x1C30), and the owner's
  projectile Manager writes it as it hands a pooled projectile out (Manager vf17 S 0x887E80: +0xB4 = the Manager's vf11,
  its +0x58; a projectile is made with -1 there, S 0xB552A0). A projectile is its owner's side's alone: the first meter
  credited every projectile to both sides, so a fighter in a boxless move went active when the other threw one (run
  `p1` on `ember/training-2`: P2's projectile came out with P1 at frame 12 of its hadouken, owners `0 2`, and P1's row
  stayed in its startup, `P1's script 370: startup 13, active 1, recovery 33`; `owner-p1-*.png`); A component's engine is asked of it as the
  game's own methods ask it (S 0x478820: while +0x18 is set, vf85): a projectile's is not at a fighter's +0x580 (reading
  it there faulted, run t24);
- the script is read no further than its committed, readable region (VirtualQuery), so a bad offset cannot fault.

`MeterFeed` gives each fighter's sample the script number, its frame, total and interrupt frame, and, in an attack
state, its phase from the attack boxes: before the first startup, inside one active, between two (or after the move
attacked) recovery, after the last recovery, whether the move touches anything or not. A follow-up script with no box of
its own keeps the move (a landing); a script with boxes after one that attacked starts the next (a cancel). A script with
no box (a fireball's throw) is startup until a projectile comes out, that frame active (the projectile's own boxes travel
and are not the fighter's), recovery after. Throws: the throw's grab box is one of the attack boxes (which kind is a
throw is not known), and the thrown fighter's Sequence state is the library's throw. A script that cannot be read gives
no phase (the library's Attack cell): the documented fallback. Contact is no longer used. A projectile's coming out is
its owner's move's alone (`MeterFeed`: `ProjectilesCameOut` per side).

The log is the meter's evidence: each side's first script in a battle ("frame meter: P1's script read: number, frame,
interrupt, total, attack boxes [s,e)"), each move once over ("P1's script N: startup, active, recovery"), each exchange's
advantage, the first projectiles of each side ("P2's projectile came out; P1 in skill, script 370 frame 12; owners of the
2 with a script: 0 2"), and the cause of an invalid sample.

## The lab

As SFV Ember's (`docs/design/beta10/training.md` there): the library's session (`training/TrainingSession.hxx`), reply
(`DummyReply.hxx`), channel (`LabCore.hxx`) and pages (`ui/TrainingPanel`), on SFxT's battle.

- Input layer. `TrainingPads` detours `training.padsPlayback` (S 0x822F00 / C 0x81DD00), thiscall on the input
  director's four pad words (+0x2C, one per player record) with the replay director: the game's lock (Start alone) and its
  own recorder's playback write the words there, and Input::Director vf9 then queues them for the frame (S 0x827E10;
  the fighters act on them the update after, the director's own lag). The lab reads and writes them after the original:
  the frame is the battle's own. Words: up 1, down 2, left 4, right 8 (the screen's), LP 0x10, MP 0x20, HP 0x200, LK
  0x40, MK 0x80, HK 0x800, Start 0x4000, Select 0x8000; the tag is MP + MK, Cross Assault and Pandora are motions and
  buttons (S 0x7D4C70). The lab's word is SFxT's with HP at 0x400 (training::FightButtons), as SFV's.
- Slots. The words of the player and the dummy are their chara records' player records (+0xA8) in the battle's live
  Setting (System +0x0C: the copy S 0x818110 makes of the Request's Setting at the battle's start, which readPads, the AI
  and the Training director re-read each frame; the Request's own is never read again). The dummy's point and partner
  play one word: the tag is recorded and played like any button.
- The dummy's control. A player record's kind (+0x1C) and device (+0x20): 0 plays its pad word, 2 is the CPU, 3
  Training's standing dummy (stance and guard from Training's options, S 0x8DA8B0). While the lab supplies the dummy's
  input (standby, recording, a playback or a reply on Player 2) both dummy records are {0, -1}: readPads leaves their
  word 0 for the lab's; after the last frame it supplied and one more (the lag), they get back what they had
  (`training::DummyControl`). The Training director puts the records back and applies the pause menu's action at each
  round's start and reset (S 0x825910): a reset under the lab's playback is followed by the lab setting them again; an
  action changed in the pause menu stands and the lab stops. A dummy the lab plays does not block by itself (no auto
  guard outside kind 3): a recording blocks by holding back.
- Hitboxes. Each attack (type 7) and hurt (type 8) box command of the script on its frame: the record's {x, y, width,
  height} from the actor's point +0xD40 or +0xB80 (int16 +0x10 for x, +0x12 for y: not 0 the first), mirrored about it
  when the action component's flag +0x418 is set (S 0x88CD60, S 0x88B810); a projectile's from its +0xF0. The battle
  camera's view and projection are View::Director's +0x70 and +0xB0 (vf9 copies them each frame, S 0x82B850); the
  fight's plane depth is the point's z. Attack kind 4 draws as the library's proximity box (a guess: the hit count skips
  it); throw boxes are not told apart. Run t25: `t25-4-battle.png`.
- What stays the game's: its pause menu's dummy action, guard and recovery options, CPU level, gauges, Reset, its own
  one-slot record and playback (as SFV Ember leaves SFV's), the key display and attack data.
- Not offered (TrainingFeatures off): position save and reset (the game's Reset does it), dummy settings rows (the pause
  menu's), typed replies, Combo check, the remote, the Data panel, hitbox parts.
- Proven with a virtual pad and keyboard made before the game starts (the game's device 0, Training's player; the pad
  runs on `ember/training-2`, `notes\sfxt\TRAINING_PARITY.md` §7): F5, F6, F7 standby and recording from the pad, F8
  playback, the dummy's reply ("any", a recorded slot), the pause menu's Change Character back to Training select, F10
  and go now's Enter in a room's Training. A developer's run can also play a recording as Player 1
  (`SFXT_DEV_LAB=<name>,<s>,p1`).

## Addresses (src/game/BattleAddresses.inc)

| Row | Steam | Community | What |
|---|---|---|---|
| training.requestCreate | 0x9B6680 | 0x9B1DD0 | Training's create-request (thiscall on the mode) |
| training.modeCtor | 0x9B5D20 | 0x9B1470 | the mode's constructor (stdcall, returns the mode) |
| training.pauseTask | 0x9B8A60 | 0x9B41B0 | the battle's pause task: pause menu at BattleEvent +0xA0, decided +0x30 |
| training.pauseMenu | 0xE25014 | 0xE1FFDC | `.?AVMenu@PauseMenu@TrainingMode@SFTK@XG@@` |
| training.modeEvent | 0xE24A74 | 0xE1FA3C | `.?AVModeEvent@TrainingMode@SFTK@XG@@` |
| training.padsPlayback | 0x822F00 | 0x81DD00 | the director's pad words' last writer (the lab's input layer) |
| fighterStates.* | 0xE36AF4.. | 0xE31AC4.. | the 29 state classes' vftables |

`python -I tools/check_addresses.py` passes on both exes.

## Left to the game's pause menu

Dummy action (stand, crouch, jump, CPU, second controller, record, playback), CPU level, the guard and recovery
options, start vitality and Cross Gauge per side, key display, attack data, Reset (MatchRestart), command list, gem
check, controller settings, Customize.

## Rollback core

Unbound. A Training battle is never a room match: `RoomBattle` arms only room matches and its driver runs the game's own
update for any other battle; `MenuFlow::EmberBattleOn` is false (Start works, no auto-leave).

## Review (thermo-nuclear, 12-04) and what is left

Fixed: the room line, band, countdown and go now moved into the library (`CallFollower`, `TrainingCallHud`, `GoNowPad`);
the Setting has one owner (`Setting.hxx`, one vector reader); the flow redirect is a pure lookup with a taken event, and a
filled launch keeps skipping as often as the game asks; one arm state; a typed dummy action; F10 has one path; script reads
bounded by the readable region; the dev switches in `DevTraining`; the shell says how a room ended (`RoomEnd`).

Fixed on `ember/training-2` (12-04, reviewed again): a projectile is its owner's alone; one `TrainingBattle` object per
battle owns the meter, the hitbox view and the lab's hold (four trackers of which battle runs were three, and the lab no
longer reads the call's view); Versus and Training fill a mode through one path (`RequestMade`, `WriteCast`,
`CheckCast<Refusal>`); the shell asks one Training layer (`SfxtTrainingLayer`) at each seam and holds no Training state;
the picker is a `PickScreen` per pick, whose rules are `RulesOf(Whose)` beside the store, and every store call names
whose pick (the dummy's board no longer shows the game's Random cell).

Left, with the reason:
- `SfxtTrainingLab` and `SfxtTrainingHost` are SFV Ember's `SfvTrainingLab` and `SfvTrainingHost` ported (as SF4's overlay
  has a third host). The next step is a library lab driver (the game-thread half, which a game feeds its pad words and
  dummy control) and a library lab host (the overlay half, with a hitbox callback), which SFxT adopts first and SFV Ember
  after. Not done: it changes SFV Ember's shape (Kate's call); the move is described for the library's owner in
  `notes\sfxt\TRAINING_PARITY.md`, "The lab host in the library".
- `ui::TrainingCallHud` draws in the v2 look what SF4's `TrainingMeter.cxx` draws in SF4's: one layout with a style
  parameter would change SF4's pixels, which this branch must not.
