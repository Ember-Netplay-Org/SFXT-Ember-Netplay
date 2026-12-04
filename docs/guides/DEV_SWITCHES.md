# Developer switches

Environment variables the launcher and the sidecar read (set them in `sfxt.env` beside the launcher, or before it
starts). Players need none of them. Ember's `xlive.dll` reads a few more of its own (`src/xlive`).

**Build** says which builds read a switch. **lab**: only a developer build (`scripts/build.ps1 -Lab`, CMake `SFXT_LAB=ON`):
the code that reads it (`src/ember/DevRoom`, `src/sfxt/DevLaunch`, `DevGrab`, `PolledFile`, `src/lab`) is not compiled
into a player build at all, and the sidecar's composition root (`src/sfxt/Sidecar.cxx`) hands it to Ember's host and the
room's battle through `SidecarLayer` and `NetplayDevelopment`, which a player build leaves empty. **both**: the player
build reads it too (the port base's own: data folder, instances, saves, fast boot, the patch, the guests, the overlay).

| Switch | Build | What it does |
|---|---|---|
| `SFXT_DATA_DIR` | both | The data folder: `sfxt.log`, `sfxt-launcher.log`, `xlive.log`, `press.txt`, state dumps (default `%APPDATA%\sfxt`). |
| `SFXT_INSTANCE` | both | Any value: several copies may run on one PC (the launcher's and the sidecar's one-game check let them). |
| (none) | sidecar | The game's Documents (save, `config.ini`, `input.ini`) are always `<data dir>\documents`: Ember's own save (docs/design/EMBER_LAUNCHER.md). `SFXT_DOCUMENTS` is no longer read. |
| `SFXT_SAVE_XUID=online` | both | A save per signed-in XUID instead of the one offline save. |
| `SFXT_FAST_BOOT` | both | `1` (default) goes straight to the main menu, `0` runs the game's own boot; the launcher's `--fast-boot on/off` saves it. |
| `SFXT_RENDER_THREAD=1` | both | Keeps `config.ini`'s render thread setting (default: forced off). |
| `SFXT_PATCH=0` | both | Serves none of the Ember SFxT Patch overlay's files. |
| `SFXT_PATCH_OVERLAY` | both | The overlay folder (the launcher sets it; default `patch\overlay` beside the sidecar). |
| `SFXT_PATCH_LOG=1` | both | Logs the first 200 file opens the overlay serves. |
| `SFXT_GUESTS=0` | both | Leaves the PS3/Vita guest characters as the build has them. |
| `SFXT_GUEST_BONES=0` | both | Lab A/B: no bone fill-in for Pac-Man. |
| `SFXT_GUEST_CACHE=0` | both | Lab A/B: no resource cache patch for the guests. |
| `SFXT_XLIVE=game` | both | The launcher gives the game the game folder's own `xlive.dll`. |
| `SFXT_DLC_DIR` | both | The DLC folder `xlive.dll` reads (the launcher sets its own `dlc` folder unless this is set). |
| `SFXT_LAUNCHED` | both | Set by the launcher for `xlive.dll`: the game was started by the launcher. |
| `SFXT_OVERLAY=0` | both | No Direct3D hooks: no overlay at all, so neither Ember's shell nor its runtime (docs/design/EMBER_SHELL.md). |
| `SFXT_NAME` | lab | A test copy's name in Ember's rooms and in the game's own Battle Profile (xlive, `src/ember/PlayerName`; the two-copy rig's `player1`, `player2`), never saved in its settings. |
| `SFXT_DEV_CLASSES=<name>:<band>[,<name>:<band>...]` | lab | What SFxT's bridge (not deployed) would send of each named player's Battle Class, band 1 (D) to 10 (Grand Master), 0 for placing ("?"): on every room member of that name (seats, Members, their cards, the results) and, for this copy's own `SFXT_NAME`, on the player's card as the rankings standing gives it (`src/ember/DevBridge`, through `SidecarLayer::standInView`; docs/design/EMBER_RANKS.md). Only the shell's view of each frame is changed. |
| `SFXT_ART_ROOT` | lab | The folder the picker reads the game's pictures and select boards from, instead of the game's (an empty folder shows the picker with none: names on quiet tiles, the roster eight across). |
| `SFXT_PRESENT_HOOK=0` | both | The overlay draws at the frame's end instead of in Present. |
| `SFXT_FORCE_PICKS` | lab | The developer's Versus (`src/sfxt/DevLaunch.cxx`, a `BattleLaunch` through `game/VersusLaunch`): `RYU/1/1,KEN,KAZ,JIN` (side 1 point, partner, side 2 point, partner; costume and colour file from 1, optional; a fourth field is the customisation block of chara info +0x28: one palette id 0-63 for every cluster, `RYU/1/2/5`, or a save slot's ten ids separated by dots, `RYU/1/1/4.4.2.3.0.0.0.0.0.0`; docs/design/EMBER_COSTUMES.md). Armed whenever the main menu is in front: the next Versus, entered from the menu or by `command.txt`, is this match, select screens skipped, every player human, back at the main menu when it ends. |
| `SFXT_FORCE_STAGE` | lab | That match's stage: `MSR` on all floors (the game's own default: floor 0, and the next floor after each round won by KO that does not end the match), or `MSR/2` on that floor only (from 0); default `UWZ`. |
| `SFXT_FORCE_RULES` | lab | That match's rounds and round seconds, `1/30`; default `3/99`. |
| `SFXT_FORCE_SEED` | lab | That match's fighter seed base, hex; default `5eed0000`. |
| `SFXT_DEV_EDIT=point` or `partner`, optionally `,<seconds>` or `,ready` | lab | That fighter of the picker's team goes to the game's Customize editor as the team page's "Customize colours" sends it (`src/ember/DevRoom.cxx`, beside the dev room; docs/design/EMBER_COSTUMES.md), at the main menu or under the shell; in a room (with `SFXT_DEV_ROOM`, once in one) only seated with both seats filled. With seconds, that long after it first could be, then every two seconds while the room refuses it (each refusal logged); with `ready`, once, as soon as the seat is Ready (the refusal's check). The edit itself is the harness's `press.txt` presses. |
| `sfxt-pick.json` | lab | A test rig's pick (the rigs' `write-pick.py`: point, partner, stage) written beside Ember's settings (`SFxTEmber`) before the start: the picker's first use takes it into the settings, in place of the saved pick, and removes it (`src/ember/SfxtPickStore`). |
| `command.txt` | lab | With `SFXT_FORCE_PICKS`: a harness writes `versus` to `<data dir>\command.txt` to enter Versus from the main menu with no pad press, `leave` to leave the battle for the main menu. |
| `SFXT_NETPLAY_BOT=<profile>[,<seed>]` | lab | Lab builds: this copy's side of a room's netplay match is played by `LabBot` (`src/lab/NetplayBot`; profiles as `SFXT_LAB_BOT`: standard (the default, never Pandora), fireballs, supers, crossarts, pandora, assault, tags, throws, corner, idle: `src/lab/LabBot.hxx`) instead of its controller. Each copy plays its own side, so two copies' inputs differ (rung R3). |
| `SFXT_DEV_ROOM=host\|guest[,<matches>]` | lab | A private room with no hands on the copy (`src/ember/DevRoom`): the host opens a private room and writes its invitation to the file `SFXT_DEV_INVITE` names, the guest joins with it; each takes its seat (P1, P2) and Readies with the picker's pick, again after every match, until `<matches>` (default 1) have been played ("dev room: done"). Every press is a runtime command: a two-copy run needs no pad, keys, mouse, focus or clipboard (`~/sf4/scratch/sfxt/int/int-pair.sh`). |
| `SFXT_DEV_INVITE=<file>` | lab | With `SFXT_DEV_ROOM`: the invitation's file (a Windows path; the host writes it whole, the guest waits for it). |
| `SFXT_DEV_TRAINING=home[,<seconds>]` | lab | Home's Training row as the runtime's command (it opens Training select), then Training select's Start three seconds later: the game's Training with the picker's team against the dummy's (docs/design/EMBER_TRAINING.md). With seconds, Ember leaves the battle that long after it runs, as a room's call does. Once, out of a room. |
| `SFXT_DEV_TRAINING=room` | lab | With `SFXT_DEV_ROOM`: seated and alone at the table, this copy takes the room's Wait in Training until its opponent sits down and the call brings it back; then it Readies as usual. |
| `SFXT_DEV_SIT_WHEN=training[,<seconds>]` | lab | With `SFXT_DEV_ROOM`: this copy takes its seat only once another member of the room is in Training (the other copy's `SFXT_DEV_TRAINING=room`), with seconds that long after it first saw them there, so its seat is the call. |
| `SFXT_DEV_TRAINING_DUMMY=<stand\|crouch\|jump\|cpu\|record\|playback>` | lab | Every Training launch's dummy starts its battle with that action (Training's setting, as the pause menu would leave it); the pause menu still changes it (src/ember/DevTraining.cxx). |
| `SFXT_DEV_LAB=<recording>[,<seconds>][,p1]` | lab | In each Training battle, that long after it runs (5 s), Ember's lab loads the named recording (its recordings folder, `<settings>/recordings/<name>.json`) into the selected slot and plays it, looping, on the dummy; with `p1`, as Player 1 (the dummy stays the game's: with `SFXT_DEV_TRAINING_DUMMY=cpu` both sides fight). |
| `SFXT_DEV_HITBOXES=1` | lab | The lab's hitbox viewer on for this process (training.json is not written). |
| `SFXT_DEV_ROOM_TYPE=classic\|arcade\|king` | lab | With `SFXT_DEV_ROOM` on the host: the room's type (the units board of a team game is Arcade's and King's). Default Classic. |
| `SFXT_DEV_LEAVE=<seconds>`, `seat:<seconds>`, `kick:<seconds>`, `close:<seconds>`, `quit:<seconds>` or `quit-seat:<seconds>` | lab | With `SFXT_DEV_ROOM`: this copy leaves the room that long into its first match (walking out mid-round), or that long after taking its seat; `kick:` and `close:` (the host) kick the other member or close the room that long after its seat (the guest may be in the colour editor: `SFXT_DEV_EDIT`, `SFXT_DEV_HOLD`); `quit:` (into the first match) and `quit-seat:` (after the seat) quit the game through `ExitProcess` on a thread of its own, the exit `EmberHost` hands to the game thread (the room is left there, the helper stops). |
| `SFXT_DEV_HOLD=<seconds>` | lab | With `SFXT_DEV_ROOM`: the first Ready waits that long after the seat, so `SFXT_DEV_EDIT`'s editor visit happens while the seat is free and the other copy can close the room on it (`SFXT_DEV_LEAVE=seat:<s>`). |
| `SFXT_DEV_RECOLOUR=<point>,<partner>` | lab | With `SFXT_DEV_ROOM`: once the first match is over, this copy's pick takes these colours (`looks::Colour`: 0 Own, 1 Second, 2-4 Custom 1-3), so the next Ready carries another seat payload; the rematch must launch with it. |
| `SFXT_DEV_DELAY=<frames>\|auto` | lab | With `SFXT_DEV_ROOM`: this copy's input delay, fixed (Auto off); default 2. `auto`: the library's Auto (the delay from the measured ping; the log's "delay -1" is Auto). |
| `SFXT_DEV_RULES=<rounds>/<seconds>` | lab | With `SFXT_DEV_ROOM`: the room's rules; default `1/30`. |
| `SFXT_DEV_GGPO_PROXY=<file>` | lab | A room match's GGPO socket moved beside the room's ports so `tools/udp_impair.py` can sit between this copy's GGPO and its helper (`src/ember/DevRoom.hxx`): GGPO binds the room's port + 2000 and sends to the room's port + 2001; the file gets `<room port> <helper port> <GGPO port> <GGPO's remote>` for `udp_impair.py --b-listen <room port> --a-target 127.0.0.1:<helper port> --b-target 127.0.0.1:<GGPO port> --a-listen <GGPO's remote>`. |
| `SFXT_LIMITER_SKEW_PPM=<n>` | lab | The game's frame period as the pacer and the limiter see it, lengthened by n parts per million (negative: shortened): a slow or fast clock for rung R5 (`src/game/FrameLimiter.hxx`). |
| `SFXT_PACE=<dead zone>,<gain>,<smoothing>` | lab | A room match's pacer knobs (`netplay::PaceTuning`): the rift dead zone in frames, the share of the excess rift repaid per sample and side, the rift average's weight; unset, 0.25, 1/60, 1/15 (SF4's are 0.75, 1/120, 1/15) (`src/ember/RoomBattle.cxx`). |
| `SFXT_LAB_FRAMES=1\|2`, `SFXT_LAB_FRAME_DUMPS=<a>-<b>` | lab | Lab builds, in a room's netplay match too (`src/lab/NetplayRecord`): the lab's frame record of every frame's first save, `frames-<session>.txt` in the data folder, and the dumps of both scopes' bytes in those frame ranges, for `tools/refdiff.py` across the two copies (where no rollback happened, a frame's first save is its confirmed state). |
| `SFXT_PRESS=1` | lab | A hex button mask written to `<data dir>\press.txt` is pressed on pad 0 for 6 frames (unattended runs). |
| `SFXT_GRAB=1` | lab | A name written to `<data dir>\grab.txt` grabs the next presented frame, the game and Ember's shell as the player sees them, through the game's device into `<data dir>\grabs\<name>.png` (`src/sfxt/DevGrab.cxx`): no window on screen, focus or compositor needed. |
| `SFXT_GRAB=1` + `stream <name> <frames> [width]` | lab | The same file starts a stream: every presented frame from the next one on, shrunk to `width` (640) wide, into `<data dir>\grabs\<name>.frames` with each frame's present number and battle frame shown (when the probe runs); `tools/frame-stream.py` reads it, finds frames shown again from earlier ones (a jump back) and writes PNGs. |
| `SFXT_DEV_FAULT=<kind>[,<seconds>]` | lab | Lab builds: the game thread faults on purpose that long (20 s) after the first frame, to prove the crash record (`src/sfxt/CrashRecord.hxx`) and the hang watchdog kind by kind: `av`, `thread`, `heap`, `stack`, `abort`, `terminate`, `purecall`, `parameter`, `hang` (`src/lab/DevFault.hxx`). Each leaves a `crash:` line and `sfxt-crash.log` in the data folder (a dump too when there is a fault context); nothing is sent. |
| `SFXT_PRESENT_PROBE=1\|2` | lab | Lab builds: what each presented frame of a room's match shows across a rollback (`src/lab/PresentProbe.hxx`): the shown frame never goes back, no frame is shown mid-replay, one `rollback:` line per rollback (shown before, loaded, replayed, shown after, the correction of the frame the player saw: fighters, poses, camera, timer, live effects, orphans), a `present: battle:` line per battle. |
| `SFXT_PAD_LOG=1` | both | Logs every change of the menu pads. |
| `SFXT_SYNCTEST=<N>[,seed][,mispredict]` | lab | Lab builds (`SFXT_LAB=ON`): the rollback core owns the forced Versus (none of the sidecar's netcode is hooked) and runs its synctest at depth N (0: the reference run, no rollback). `src/lab/LabOptions.hxx` lists the lab's own switches: `SFXT_LAB_BOT`, `SFXT_LAB_SEED`, `SFXT_LAB_X1`, `SFXT_LAB_DISCOVER`, `SFXT_LAB_BYTES`, `SFXT_LAB_SHOTS`, `SFXT_LAB_HITCH_MS`, `SFXT_LAB_SOUND`. |

## The launcher's own switches

| Switch | What it does |
|---|---|
| `--game <folder>` | Plays that copy for this start; the remembered folder stays as it is. |
| `--remember-game` | With `--game`: keeps that folder as the player's choice. |
| `--choose-game` | Opens the folder page first. |
| `--render-page <page> <png>` | Draws one launcher page into a 940 x 720 PNG and ends; nothing starts and nothing is read from input. `<page>`: `folder` (on the `--game` folder, or none), `save`, or a result's name from `src/sfxt/GameCheck.hxx` (`Name`: `offline`, `folder-gone`, `no-game`, `not-the-game`, `retail-2012`, `steam-copy`, `cannot-write`, `wont-start`, `exited-early`, `exe-changed`) for its problem page about the `--game` folder. |