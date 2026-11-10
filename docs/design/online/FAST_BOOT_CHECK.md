# Fast boot: real-game check (FBC)

Package FB (`FAST_BOOT.md`, BUILD_PLAN "#### FB") checked on this PC, 2026-11-08, with the Community Fix v1.1
`SFTK.exe` (fc1d9604) from a junction copy (`D:\sfxt-re\tmp\fbc\game`), started through the built `SfxtLauncher.exe`
(online/native 2ac603ab, then this branch). Evidence: `D:\sfxt-re\tmp\e2e-runs\20261108-2112-fastboot\` (one folder
per run: `sfxt.env`, `data\sfxt.log` with `SFXT_PAD_LOG=1`, `data\xlive.log`, `rx3.log`, `shots\`).

Saves: every run used the RX3 Documents redirect (`SAVES.md` §3 recipe A, done by `rx3.js` attached to the
launcher's child), so the player's real `Documents\CAPCOM\SFTK` was never used. Its 1,808 files hash the same before
and after (`documents-before.sha256` = `documents-after.sha256`). Run 1 made the seed save from an empty root (first
start). The seeded runs use copies of that save.

## Results

| Check | Run | Result |
|---|---|---|
| Main menu ≤ 25 s, `fastboot:` lines | 7 (game's own xlive) | **pass**, `fastboot: main menu after 11.7 s (1 Start press)`, no input |
| | 8 (Ember xlive) | **pass**, 15.5 s. Every Start shows `ID_DLG_DLC_0001` and needs one OK (below). Here the OK came from `SFXT_PRESS` at 14 s |
| No intro movies or logos | 2-9 | **pass**, `AutoSave Transit Next` then `fastboot: AutoSave Next -> Title (logos, opening skipped)`. No `Logo*` or `Opening` rows |
| No attract demo, main menu idle 60 s | 3, 8 | **pass**, no flow row in 60 s (`menu-idle60.png`) |
| No attract demo, title idle 60 s (main menu Back) | 3, 8 | **pass**, after `MainMenu Transit Back`/`AdvertiseComeBack Launch Init` there is no `Title Transit Cancel` and no `DemoBattle` in 60 s (`title-idle60.png`, `12-title-idle60.png`) |
| `SFXT_FAST_BOOT=0` is the stock boot | 4, 6 | **pass**, `fastboot: off`, the Logo* and Opening rows, shots of the auto-save notice, NVIDIA and CRIWARE, the title with PRESS START at 50 s, then `Title Transit Cancel` and `DemoBattle` (shot `t075`) |
| Fresh profile reaches "create new save data" | 1, 9 | **pass**, `dialog: ID_DLG_SRG_0102` at 10 s (`01-srg0102.png`, Yes is the default). It waits: fast boot does not answer it (no `SRG_0105` 5 s later). A confirm creates the save, then `DLC_0000`, `DLC_0001` and the main menu. The first-start `GAM_0100` (Tutorial?) confirmed opens `TutorialMode`, and no `SRG_0307` appears |
| Menus take input after the injected Start | 3, 8 | **pass**, `SFXT_PRESS` down/up and keyboard Down move the main menu cursor (`04-kbd-down.png`, `05-press-up.png`). Keyboard Start works on the come-back title |
| A gamepad drives the menus | none | **not run**: no XInput pad is connected here. The run logs list all four XInput slots as `(not connected)` |

## What failed and what changed

**Injected Start on an empty XInput slot (fixed).** The merged `PickDevice` took the first device that is not a
keyboard or mouse by class name. The game always lists four `PadDevice`s (XInput slots 0-3), so it took slot 0 even
with no pad there: `pad 0 gets device 0`. The game then gave that device the title's Start, and with it the active
controller. On this PC pad 0 moved to the keyboard on the next frame, and nothing visible broke. That is the §7 risk
1 case, though: with a pad on slot 1, Start went to empty slot 0. Now `PickDevice` takes only connected devices, and
a connected non-keyboard wins: `pad 0 gets device 4 of [0 PadDevice (not connected), …, 4 DirectInputDevice, …]`.
"Connected" is the device's own status in vtable slot 7, which returns 0 when it can be read:

- `PadDevice::vf7`: C 0x52E070, S 0x52D7E0. It returns `-(inputMgr->vf9(slot) != 1)`, and the slot state is 1 after
  a successful `XInputGetState` (C 0x580A00).
- `DirectInputDevice::vf7`: C 0x52EA10, S 0x52E130, the same check.
- The keyboards return 0: C 0x4BF1F0, S 0x511580.

These are Hex-Rays reads of the RTTI-named vtables in both builds. Unit test: `SfxtFastBoot` `Devices()`.

**`ID_DLG_DLC_0001` "Your downloadable content could not be loaded properly" on every Start (not FB).** Title vf50
(C 0x9F72E0) opens it when the DLC loader (`DLC::LoaderXenon`, global C 0x11C8538) ends in state 3. Bisected:

- It shows with fast boot (runs 2, 3, 5, 8), with the intro rows left in (experiment x9), without the dialog hook
  (x8), with the keyboard as the injected device (x7), and **on the stock boot** (run 6: `SFXT_FAST_BOOT=0`, Start
  at the first title, shots `after-start-2..4`).
- It does **not** show with `SFXT_XLIVE=game` (run 7).

So Ember's xlive makes the game's DLC load fail. That belongs to the xlive packages, not to FB. Until it is fixed, a
fast boot stops once at that OK, and so does a stock boot. The e2e harness must OK `ID_DLG_DLC_0001` (`SFXT_PRESS`
0x40) as well as `SRG_0102`.

## Notes for the harness

- **SFxT reads the keyboard while it is in the background** (DirectInput). Keys typed into other windows reach the
  menus. During runs 1, 2 and 1b a person was working at this desktop (VS Code, F10 and Enter), and that answered
  dialogs, opened the room overlay and started a benchmark. The pad log (`SFXT_PAD_LOG=1`) shows such presses as
  keyboard devices 6/7 with no `match: test press` line. Judge idle checks only together with the pad log.
- `game-drive.ps1` taps Alt to take the focus. Twice an Alt tap was followed by a confirm on keyboard device 6 (a
  dialog answered, a long held confirm). That may have been the other user's typing, so this is a guess. The
  harness's `GameWindow.psm1` has the same Alt tap. These runs took pictures with `Save-GameShot -Method Print` (no
  input) and sent keys after an F13 tap (`D:\sfxt-re\tmp\fbc\keys.ps1`).
- `SFXT_PRESS` Start (0x4000) does nothing on a title reached with Back: pad 0 has no device there (`dev -1`), and
  `PadPressed` needs one. Use a keyboard Enter, or let fast boot press Start (first title only).
