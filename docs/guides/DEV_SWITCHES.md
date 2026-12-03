# Developer switches

Environment variables the launcher and the sidecar read (set them in `sfxt.env` beside the launcher, or before it
starts). Players need none of them. Ember's `xlive.dll` reads a few more of its own (`src/xlive`).

| Switch | What it does |
|---|---|
| `SFXT_DATA_DIR` | The data folder: `sfxt.log`, `sfxt-launcher.log`, `xlive.log`, `press.txt`, state dumps (default `%APPDATA%\sfxt`). |
| `SFXT_INSTANCE` | Any value: several copies may run on one PC (the launcher's and the sidecar's one-game check let them). |
| `SFXT_DOCUMENTS=instance` | The game's Documents (save, `config.ini`) are `<data dir>\documents`. |
| `SFXT_SAVE_XUID=online` | A save per signed-in XUID instead of the one offline save. |
| `SFXT_FAST_BOOT` | `1` (default) goes straight to the main menu, `0` runs the game's own boot; the launcher's `--fast-boot on/off` saves it. |
| `SFXT_RENDER_THREAD=1` | Keeps `config.ini`'s render thread setting (default: forced off). |
| `SFXT_PATCH=0` | Serves none of the Ember SFxT Patch overlay's files. |
| `SFXT_PATCH_OVERLAY` | The overlay folder (the launcher sets it; default `patch\overlay` beside the sidecar). |
| `SFXT_PATCH_LOG=1` | Logs the first 200 file opens the overlay serves. |
| `SFXT_GUESTS=0` | Leaves the PS3/Vita guest characters as the build has them. |
| `SFXT_GUEST_BONES=0` | Lab A/B: no bone fill-in for Pac-Man. |
| `SFXT_GUEST_CACHE=0` | Lab A/B: no resource cache patch for the guests. |
| `SFXT_XLIVE=game` | The launcher gives the game the game folder's own `xlive.dll`. |
| `SFXT_DLC_DIR` | The DLC folder `xlive.dll` reads (the launcher sets its own `dlc` folder unless this is set). |
| `SFXT_LAUNCHED` | Set by the launcher for `xlive.dll`: the game was started by the launcher. |
| `SFXT_OVERLAY=0` | No Direct3D hooks: no overlay at all. |
| `SFXT_PRESENT_HOOK=0` | The overlay draws at the frame's end instead of in Present. |
| `SFXT_STATS=1` | The F8 stats line from the start. |
| `SFXT_NET_WINDOW=1` | The F9 window's test pair: the other copy's IP and both UDP ports, then Host on one copy and Join on the other. |
| `SFXT_DELAY=N` | The pair's input delay, 0 to 8 frames (default Auto from the last ping, 2 before one). |
| `SFXT_FORCE_PICKS` | The next Versus is this match, select screens skipped: `RYU/1/1,KEN,KAZ,JIN` (side 1 point, partner, side 2 point, partner; costume and colour optional). |
| `SFXT_FORCE_STAGE` | That match's stage and floor, `UWZ/0`. |
| `SFXT_ALL_HUMAN=1` | Every player of the forced match is human (netplay feeds both sides). |
| `SFXT_BOT=1` | This copy's netplay pad, and both pads in the lab, come from a bot that mashes and plays specials. |
| `SFXT_BOT_SUPERS=1` | Half the bot's moves are supers. |
| `SFXT_ROOM_FIREBALLS=1` | The bot throws a fireball in 3 of 4 moves. |
| `SFXT_PRESS=1` | A hex button mask written to `<data dir>\press.txt` is pressed on pad 0 for 6 frames (unattended runs). |
| `SFXT_CONFIRM=<hex>` | The button pressed while the forced picks drive a select screen (default `40`). |
| `SFXT_PAD_LOG=1` | Logs every change of the menu pads. |
| `SFXT_HITCH_MS=N` | Logs a battle frame slower than N ms with its parts (default 50, `0` off). |
| `SFXT_STATE_DUMP=1` | In netplay, every 10th frame's hashed state to `<data dir>\state-<session>-<frame>.txt`. |
| `SFXT_GGPO=N` | Every battle runs through a GGPO sync test with an N-frame window. |
| `SFXT_ROLLBACK_STRESS=N` | Rolls the battle back N frames every N frames and compares the replayed state. |
| `SFXT_DOUBLE=1` | With the stress test, each span is replayed twice. |
| `SFXT_CHECK_ALL=1` | The stress test compares render-only state too. |
| `SFXT_EXTRA=1` | The stress test saves and restores the state no memento holds (netplay always does). |
| `SFXT_WATCH=1` | Hardware write watches on the first fighter's fields that once desynced. |
| `SFXT_LAB=N` | One copy, forced all-human Versus with `SFXT_BOT`: every 10th frame, roll back N frames, replay and compare. |
| `SFXT_LAB_EVERY=N` | Frames between the lab's checks (default 10). |
| `SFXT_LAB_MISPREDICT=1` | The lab's replays run on a prediction first, then on the real inputs. |
| `SFXT_LAB_KO=n,m` | The lab replays across each KO with one side's input predicted. |
| `SFXT_LAB_RECORD=1` | The lab starts the replay recorder each round, as an online battle does. |
| `SFXT_LAB_WATCH_RNG=1` | The lab watches writes to the battle's global random seeds. |
| `SFXT_LAB_CLOCK=1` | Lab experiment: the clock's tail goes back with a restore. |
| `SFXT_LAB_RESTORE=<names>` | Lab experiment: these fighter components go back with a restore. |
| `SFXT_PROJLOG=1` | Logs every advance of a projectile's timers. |
| `SFXT_PROJ_CAMERA=1` | Keeps the game's own projectile camera test (A/B). |
| `SFXT_EFFECT_RESIM=1` | Resims tick the effects as the game does (A/B). |
| `SFXT_DECOR_RESIM=1` | Resims update the stage decor as the game does (A/B). |
| `SFXT_SOUND_LOG=1` | Logs every battle sound call; `baseline` also puts the bot on both pads in an offline battle. |
| `SFXT_SOUND_HOLD=1` | Real sounds follow GGPO's confirmed frame. |
| `SFXT_SOUND_START_MS=N` | Every sound of an offline battle starts N ms into its cue. |
| `SFXT_SYNCTEST=<N>[,seed][,mispredict]` | Lab builds (`SFXT_LAB=ON`): the rollback core owns the forced Versus (none of the sidecar's netcode is hooked) and runs its synctest at depth N (0: the reference run, no rollback). `src/lab/LabOptions.hxx` lists the lab's own switches: `SFXT_LAB_BOT`, `SFXT_LAB_SEED`, `SFXT_LAB_X1`, `SFXT_LAB_DISCOVER`, `SFXT_LAB_BYTES`, `SFXT_LAB_SHOTS`, `SFXT_LAB_HITCH_MS`, `SFXT_LAB_SOUND`. |
