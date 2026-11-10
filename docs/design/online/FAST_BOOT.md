# SFxT fast boot: no intro movies, no PRESS START, no attract demo

Goal: on start the game goes straight to the main menu: no logos, no opening movie, no
"PRESS START" wait, and the attract demo never starts. For players this is an option (default
on). For the e2e harness it is always on. The save load and the first-start dialogs still run,
because skipping them is what causes "Failed to load game" (§5).

Addresses: **C** = Community Fix v1.1 `fc1d9604` (the target), **S** = Steam unpacked (Hex-Rays,
RTTI names). How each one was verified:
- **tbl**: already in the sidecar build table (`System.cxx`), and the method below agrees.
- **rtti**: the same class, subobject offset and vtable slot in `flow\fix11_rtti.json` and
  `flow\steam_rtti.json`.
- **win N**: the masked byte window (`port_addresses.py`, relocations and rel32 masked) of N bytes
  matches exactly once in C `.text`.
- **Δ**: the window matches two places. The pick is the one at the same S→C delta as its
  unique-matched neighbours (Advertise code is S−0x4760, FileError is S−0x4780).
- **dis C**: disassembled in `fix11.exe` with capstone. The excerpts below are S Hex-Rays
  unless they say C.

Tools and dumps: `D:\sfxt-re\tmp\ida-fastboot\` (private Steam copy `fb-steam.i64`) and this
task's scratchpad (`title.txt`, `root.txt`, `autosave.txt`, `mov.txt`, `port*.py`).

## 1. The boot graph is data (`boot\game\flow.emz`)

The rows, from the decoded `flow_patch.txt` (rows 1-2, 270-297):

```
Game,Launch,Init,Boot                 Boot,Transit,Next,Advertise
Advertise,Launch,Init,AutoSave        AdvertiseComeBack,Launch,Init,Title   (main menu Back)
AutoSave,Transit,Next,LogoCapcom      LogoCapcom→LogoNvidia→LogoDOLBY→LogoCRI→LogoScaleform (Next, White_10 fades)
LogoNvidia,Cancel,LogoDOLBY   LogoDOLBY,Skip,LogoCRI   LogoCRI,Skip,LogoScaleform   LogoScaleform,Skip,Title
LogoScaleform,Transit,Next,Opening    Opening,Transit,{Next|Cancel},Title,FadeOut_Black_1,FadeIn_Black_30
Title,Transit,Cancel,DemoBattle       Title,Transit,Title,Title
DemoBattle,Transit,Next,LogoCapcom2 → LogoNvidia2 → LogoDOLBY2 → LogoCRI2 → LogoScaleform2 → Opening → Title
DemoBattle,Cancel,Title   Logo*2,Cancel,Title
Advertise,Transit,Next,MainMenu       Advertise,Transit,Invitation,Invitation
```

`Advertise::RootEvent::vf1_o16` (S 0x9FE050, C **0x9F98F0** rtti) registers the states AutoSave,
LogoCapcom, LogoNvidia, LogoDOLBY, LogoCRI, LogoScaleform, LogoCapcom2…LogoScaleform2, Opening,
Title and DemoBattle, then launches `Init`. Its message handler `RootEvent::vf0` (S 0x9FDB70, C
**0x9F9410** rtti) takes these messages from the child states:

```c
if (msg == "PreloadDemoBattle") sub_BAC9B0(this, .., "Cancel", 1);     // preload the Cancel target (DemoBattle)
else if (msg == "PreloadCancel")  this[1]->vf5(0);                      // drop the preload
else if (msg == "PreloadMainMenu") post(this, "PreloadMainMenu");       // up to the Game flow
else if (msg == "ExitAdvertise")  Transit(invite ? "Invitation" : "Next");  // → MainMenu
```

`FlowRowHook` (C **0xBD2900** tbl, win 64) already sees every lookup (Match.cxx). It rewrites
the Versus rows, so a substitute row is known to work: the machine uses the row it gets back.

## 2. Intro movies and logos

**Opening** (vft C 0xE1AF40 rtti):
- `vf1_o16` (Created), C **0x9F56B0** rtti / S 0x9F9E10: allocates a `Movie::MovieManager`
  (S ctor 0x7D8750). It calls `MovieOpen` (C **0x7D4060** win 64 / S 0x7D8C80): the name comes
  from `MovieName` (C **0xBD98B0** win 64 / S 0xBDE3A0); case 0 is `opening/xop_01_low` when a
  quality value ≤ 1, else `opening/xop_01`; case 5 is `nvidia/TheWay_1280x800`. It then calls
  `IMovieControl::vf0(path "/movie/…​.wmv", 1, 2, volume, 0,0,0, 1280, 720)`.
  ```c
  if (!MovieOpen() || !sub_7D8AB0(v3) || !sub_7D89D0(v3)) sub_7D88F0();  // any failure: free all, control = 0
  ```
- Update, C **0x9F51C0** (win 96) / S 0x9F9920:
  ```c
  if (padmgr && AnyPadPressed(0x40C0) || activeUser->vf6(32))   // Start|confirm|back, or an invite
      next = S 0x9F9840 / C 0x9F50E0 (Δ);                         // skip: fade out → Cancel → Title
  if (!movie || !*movie || (*movie)->vf9())                         // no movie, or it ended
      next = S 0x9F9690 / C 0x9F4F30 (Δ);                         // stop, free → Next → Title
  ```
  So a skip by button is built in for Opening: any of Start, confirm or back. The logos have the
  Skip/Cancel rows above (DOLBY, CRI, Scaleform, Nvidia); their press check was not decompiled
  (guess: `LogoEventBase::vf8_o16`, C 0x9F8BC0 rtti).
- **A movie that fails to open is handled.** The control is freed and the next update sees no
  movie, so it goes on to Next. The install itself shows this: `stream\CMN\movie\opening\` has
  `xop_01_low.wmv`, `xop_01_low1.wmv` and `xop_01_backup.wmv`, but **no `xop_01.wmv`**, so the
  high-quality branch already opens a missing file. Redirecting the movie read through the patch
  overlay would therefore work for Opening. Logo_Nvidia (vf1_o16 C 0xAE95D0 rtti) was not
  checked for this (guess: the same MovieManager path). The code-level skip below is preferred:
  it also drops the logo screens and their fades, which a missing movie does not.

## 3. The title ("PRESS START")

`Advertise::Title` (vft C **0xE1AAEC**, +16 at 0xE1AC10, rtti) is a chain of per-slot steps. Each
step picks the next one with `SetNext(slot, thunk, 0)` (C **0x442A60** win 128 and dis C;
usercall: edi = title, stack slot/fn/0, `ret 0Ch`). Each thunk jumps through a Title vtable slot.

- `vf5_o16` (Enter) C **0x9F81C0** rtti: builds UPDATE, GFX UPDATE and RENDER tasks. UPDATE
  starts at vf37 → vf41 (C 0x9F6C60, waits for SaveDataController idle) → **vf42 titleWait**,
  with the slot counter set to 180.
- **vf42 titleWait** C **0x9F7F40** (tbl, rtti, win 64, dis C) / S 0x9FC6A0:
  ```c
  if (user = activeUser+28; user && user->vf2()) { vf40(); se(); SetNext(slot, →vf38); }      // C 0x9F7FC7
  else if (StartOrConfirmAnyPad()) { ...; se(); SetNext(slot, →vf39); }                     // C 0x9F8018, 0x9F8071
  else if (*counter <= 0) { post("PreloadDemoBattle"); SetNext(slot, →vf43); *counter = 420; }
  else --*counter;
  ```
  C bytes: `009f80db 8b08 mov ecx,[eax] / 85c9 test / 7e08 jle 0x9f80e9 / 49 dec / 8908 mov / e999000000 jmp 0x9f8182`.
  `push 0xE1A194` = "PreloadDemoBattle". At C 0x9F817C, `c700a4010000` stores 420. S has the
  same bytes at 0x9FC83F (jle) and 0x9FC8DC.
- `StartOrConfirmAnyPad` C **0xB8EF40** (win 64, dis C) / S 0xB93B70: for each pad 0..3 it calls
  `PadPressed(i, 0x4040)` (C 0xB8EED0 → C **0x7A5B10**, dis C). That function needs the pad entry's
  device `[mgr+56*i] >= 0` and tests the pressed word `[entry+8]`. The pad manager global is C
  **0x11CAEBC**. On a hit, if the active controller (C global **0x11C9710**, `vf19(0)`) is -1, it
  is set to the pressing pad's device (`vf18`). **The first Start press assigns the player's
  controller.**
- vf38 C **0x9F7870** (rtti, dis C): it only waits for `StartOrConfirmAnyPad()` and then goes to
  vf46.
- vf39 → vf46 (C 0x9F6A40: SaveDataController reset) → vf47 (C 0x9F7A80: save load starts, S
  `sub_43CA70`) → vf48 (C 0x9F7500: the `ID_DLG_DLC_0000` dialog, wait global C 0x11C14E4 = 100
  set at C 0x9F7680) → vf49…vf55 (the DLC dialogs, §5) → vf56 → vf57 (C 0x9F78F0, posts
  `PreloadMainMenu` once the load is done) → **vf44** (C 0x9F6B00, posts `ExitAdvertise`, then
  idles) → RootEvent `Next` → MainMenu.
- **vf43 titleDemoWait** C **0x9F7B80** (tbl, rtti): a press here posts `PreloadCancel` and goes
  to vf38/vf39. After 420 more frames it posts **"Cancel"**, which is the `Title,Cancel,DemoBattle`
  row (the attract demo).

So the press only *starts* the save load and the DLC checks. It does not skip them. Fast boot
must make the press happen and must not jump to vf44.

## 4. The attract demo

The only trigger is the titleWait countdown (180 frames, then PreloadDemoBattle and vf43, then
420 frames, then Cancel → DemoBattle, vft C 0xE1AE20, vf1_o16 C 0xB35920 rtti). The demo then
loops back through the Logo*2 rows and Opening to Title. Nothing in the flow rows sends MainMenu
to the title on its own: the only way back is `MainMenu*,Transit,Back,AdvertiseComeBack`. That
the main menu has no idle timeout is a **guess**, because no timer was found. If the countdown
never expires, no demo can start, whichever way the title was entered.

## 5. First start (fresh profile): the dialogs fast boot must keep

Texts are from `patch\ENG\ui\message_box\message_box.m4s`. Dialogs open through `DialogOpen` C
**0x9E03A0** (win 64, dis C; thiscall on the dialog manager, 12 stack args, `ret 30h`,
`[ebp+0Ch]` = `std::string*` id).

| When | Id | Text | Code (C) | Fast boot |
|---|---|---|---|---|
| every boot, AutoSave | SRG_0311 | "This game has an auto-save feature. Do not turn off your computer while the auto-save icon is displayed." | 0x9F4710 (win 64); timer `[esi+98h]=300` at 0x9F475D; closes itself (`--this[38] <= 0` in S 0x9F8D20), then `Next` | keep (≤ 5 s). The AutoSave state also posts `TrophyInstallStart` (AutoSave vf5_o16 C 0x9F4930 rtti) |
| after Start | SRG_0128 | "Checking saved data..." | SaveDataControllerImplWin32 | keep |
| after Start, no save | **SRG_0102** | "Cannot find saved data. Would you like to create new save data?" (Yes/No, type 257) | C **0x7F9840** (win 96) | **must be answered** (Yes) |
| answering No | SRG_0101 | "A storage device has not been chosen. Would you like to continue without saving?" | S 0x8021C0 | must not happen in tests |
| saving | SRG_0105 | "Saving content. Please do not turn off your computer." | S 0x7FE680 | keep |
| every Start | DLC_0000 | "Checking downloadable content..." | Title vf48, 100 frames | keep (≈ 1.7 s) |
| DLC problems | DLC_0001 / 0100 / 0004 | load failed / Gem Units formatted / "Cannot find your downloadable content. Settings in Customize will be returned to default." (OK) | Title vf50 / vf52 / vf54 | must be OKed if shown. That DLC_0004 shows on a fresh profile is a **guess** |
| a mode launched with no save loaded | **SRG_0307** | "Failed to load game. The game cannot continue. Returning to the Title Screen." | `FileError::vf5_o16` C 0xAE7DA0 (rtti) → check C 0xAE7CF0 (Δ) → dialog C 0xAE7B20 (win 256) | this is the failure seen when the chain above was cut |

The FileError check (S 0xAEC470):

```c
if (!saveCtl) return SetNext(.., FailedLoad);
if (!saveCtl->vf8() && (!saveCtl->vf19() || !sub_7EDF20())) return SetNext(.., FailedLoad);  // ID_DLG_SRG_0307
```

Fast boot only presses Start. Everything after the press runs as it does for a player, so fast
boot cannot cause SRG_0307. It also does **not** answer SRG_0102 or the DLC OK dialogs. A
player answers them once. The e2e harness answers them with `SFXT_PRESS` (confirm 0x40), or
starts from a seeded save (BUILD_PLAN FIRST-START). That the default cursor of SRG_0102 is on Yes
is a **guess**: check it with a shot.

## 6. Hook plan

`FastBoot()`: `SFXT_FAST_BOOT` unset or not "0" means on. The launcher's player option (default
on) writes `SFXT_FAST_BOOT=0|1` into `sfxt.env`. The e2e harness sets `1`. One log line at attach:
`fastboot: on|off`.

| # | Where (C / S) | What it does |
|---|---|---|
| H1 | `FlowRowHook` (existing, C 0xBD2900) | If `FastBoot()` and the row is state `AutoSave`, kind `Transit`, message `Next`, return `g_flowRow("Next", map, "Opening", "Transit")`: the game's own `Opening,Transit,Next,Title,FadeOut_Black_1,FadeIn_Black_30` row. All logos and the opening are skipped. AutoSave (notice, `TrophyInstallStart`) still runs. Log `fastboot: AutoSave Next -> Title (logos, opening skipped)`. Also time `Advertise,Transit,Next` (to MainMenu) and log `fastboot: main menu after %.1f s` from process start. |
| H2 | `TitleWaitHook` (existing, C 0x9F7F40) + new hook on Title vf38 (C 0x9F7870 / S 0x9FBFD0, thiscall `(title, slot)`, `ret 4`) | Once per session, before the first MainMenu row: if fast boot is still pending, set `g_fastBootPress`. `PadUpdateHook` (Match.cxx) consumes it on its next call: on the first pad entry with device `>= 0`, it ORs Start 0x4000 into held [1], pressed [2] and repeat [4] for that one frame, the same way `SFXT_PRESS` does. Re-arm at most every 10 frames while the title is still waiting (it re-enters H2), at most 5 times. Log `fastboot: Start at the title (pad %d)`. The game's own path then assigns the controller and runs the save load. The fast-boot press goes ahead even when `TitlePaused()` is true (an early `SFXT_ROOM`), so the title does not wait for the room. Only the countdown stays paused. |
| H3 | titleWait countdown, C **0x9F80DF** / S 0x9FC83F | If `FastBoot()`: check the 9 bytes at C 0x9F80DB = `8B 08 85 C9 7E 08 49 89 08`, then write `EB 03` at 0x9F80DF (`jle` becomes `jmp 0x9F80E4`, the existing `jmp` to the epilogue). The counter freezes, so there is no `PreloadDemoBattle`, no vf43 and no DemoBattle, also on a later AdvertiseComeBack title. A mismatch logs `fastboot: countdown bytes differ, demo not disabled` and skips. Build table: `fastBootCountdown`. |
| H4 (test aid, optional) | `DialogOpen` C 0x9E03A0 / S 0x9E4C60 | Log `dialog: %s` (the id string) and call the original. The e2e harness and the launcher's "no save yet" check read `dialog: ID_DLG_SRG_0102`. Build table: `dialogOpen`. Since UNLOCK it is on with or without fast boot, and FLOW answers the first-start notices (NOTICES.md). |

The title a player reaches with main menu Back is left alone (no auto-press): it waits for
Start, and H3 means it never starts the demo. A setting `SFXT_FAST_BOOT=2` that auto-presses
every title was considered and is not needed.

New build-table fields (C / S): `titlePressWait` 0x9F7870 / 0x9FBFD0, `fastBootCountdown`
0x9F80DF / 0x9FC83F, `dialogOpen` 0x9E03A0 / 0x9E4C60. The rest already exist: `flowRow`,
`titleWait`, `titleDemoWait`, `padUpdate`.

## 7. Risks

- **Controller assignment.** The injected Start makes the injected pad the active controller.
  Pad 0 is the one `SFXT_PRESS` used successfully, and is probably the keyboard. If the menus
  then accept only that device, a gamepad player is locked out until they go Back to the title.
  Mitigation (done for the pick (connected only), gamepad behaviour untested until §8 step 3;
  `FAST_BOOT_CHECK.md`: "connected" is the device's vtable slot 7, and an empty XInput slot is never
  picked): inject on the first pad whose device is a controller when one is connected.
  Known limit: the pick and the Start happen in the same frame, so a pad that is not connected on
  that frame does not get the boot's Start.
- **Substitute row.** H1 relies on the machine taking `to` and the fades from the returned row
  (the `from` is Opening). The Versus substitution works the same way. If it did not, the log
  would show the title never reached: fall back to the row `LogoScaleform,Skip`.
- **Skipped logos.** No state work was found in them: Title is entered without them from
  AdvertiseComeBack, and Opening and Title both call `sub_B4CED0` themselves.
- **Code bytes (H3).** They are checked before the write. Steam has the same layout.
- **Invitations.** Opening and Title also react to `activeUser->vf6(32)`, and `ExitAdvertise` can
  go to `Invitation`. Fast boot does not change this.

## 8. Test recipe (do not run while the desktop is shared)

1. Seeded profile, `SFXT_FAST_BOOT=1`, start through the launcher. In `%APPDATA%\sfxt\sfxt.log`,
   wait (90 s timeout) for these lines in order: `fastboot: on`, `fastboot: AutoSave Next ->
   Title`, `fastboot: Start at the title`, `dialog: ID_DLG_DLC_0000`, `fastboot: main menu
   after N s`. Pass: **N ≤ 25 s** (budget: the boot phases, the 5 s notice, 1.7 s DLC check and
   fades; record the measured value). Then
   `powershell -File D:\sfxt-re\tools\game-drive.ps1 shot <run>\menu.png`: the main menu top
   (Arcade highlighted).
2. Idle 60 s on the main menu: no `DemoBattle` or `Title Cancel` row in the log (log Advertise
   rows under fast boot). `game-drive.ps1 keys Esc`, so the title shows. Wait 30 s and take a
   shot: still the title, no demo. Then `keys Enter`: back on the main menu.
3. With a gamepad connected: repeat 1, then move the cursor with the pad and with the keyboard.
   Both must work (risk 1).
4. `SFXT_FAST_BOOT=0`: a shot about 8 s in shows a logo, the title waits for Start, and after
   about 10 s idle the demo starts (regression of the normal path).
5. Fresh profile (an empty `SFXT_DATA_DIR` and save folder, `SFXT_SAVE_XUID=online` per
   instance): expect `dialog: ID_DLG_SRG_0311`, the fast-boot Start, then `dialog:
   ID_DLG_SRG_0102`. Press confirm via `press.txt` (0x40), OK any `ID_DLG_DLC_*`, and reach the
   main menu. Then start Versus: there must be no `dialog: ID_DLG_SRG_0307`. Take shots of each
   dialog for the guide.
