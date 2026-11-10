# SFxT native online: the game's notices on the way to the main menu (UNLOCK)

Package UNLOCK (BUILD_PLAN §3). Addresses are Community Fix v1.1 `SFTK.exe` (fc1d9604, C) and Steam unpacked
(662b50cd, S). Hex-Rays in copies of `fix11.i64` and `steam.i64` (`unlock-*.i64`); the two builds' functions below were
compared byte for byte with relocations masked. Texts are from `patch\ENG\ui\message_box\message_box.m4s` and
`message_box_patch.m4s` (table at +0x20: 8-byte entries of two self-relative offsets, the id in ASCII and the text in
UTF-16).

## 1. What went wrong

On a save's first run the main menu shows `ID_DLG_UNL_0011` ("A new title has been unlocked. It can be set in the
Battle Profile section of the Customize menu.") right after `fastboot: main menu`. FLOW's main menu presses (Down,
Down, Confirm, then Confirm again) went to that notice and to the menu behind it, and the host landed on Versus
(`D:\sfxt-re\tmp\e2e-runs\20261109-0509-m1-2pc-run3and4`, run 3 on both PCs; M3's clean attempt 1). The next run on
the same saves (run 4) showed no notice and walked to the lobby. The e2e saves were whatever the last run had left in
the real `Documents\CAPCOM\SFTK\savedata\00090000e2e0000<n>` (SAVES.md recipe B), so whether a run met the notice
depended on the runs before it.

## 2. The dialogs

`DialogOpen` (C 0x9E03A0 / S 0x9E4C60), thiscall on the dialog manager, 12 stack arguments: the **type**, the id
(`std::string*`), ...; it returns a **handle** (a counter, C global 0x11C14E8). The type's low byte is the buttons:
0 none (closes by itself), 1 Yes/No, 2 OK.

The dialog manager is what C 0x40C6B0 / S 0x4168A0 returns (every DialogOpen call site: `call 40C6B0h; mov ecx, eax`).

| Manager field | Meaning (manager update C 0x9E06E0 / S 0x9E4FA0) |
|---|---|
| +0x0C | the shown `MessageBoxWindow` (S vftable 0xE2342C; ctor C 0x9DDA20 stores the handle at +0x64) |
| +0x14 | the step: 0 idle, 1 asked (DialogOpen), 2 shown, 3 close asked, 4 closing, 5 an older one closing first |
| +0x40 | the newest handle |

| Window field | Meaning |
|---|---|
| +0x48 | state: 0-2 opening, **3 idle and reading the pads**, 4 closing, 5 and up gone |
| +0x64 | its handle |

The window reads the pads only in state 3 (C 0x9DFBC0 / S vf5 0x9E4480): Up (0x1) and Down (0x2) move the cursor,
Confirm (0x40) picks it, Back (0x80) cancels; any pad when no device is set for it. The game's own waits (C 0x9F2240
and many more) treat a dialog as done when the manager's window is gone, is another handle's, or has a state above 4.

## 3. The notices, in the order a first start shows them

| When | Id | Text | Buttons | Answer (FLOW) |
|---|---|---|---|---|
| boot, AutoSave | SRG_0311 | "This game has an auto-save feature. Do not turn off your computer while the auto-save icon is displayed." | none | closes by itself |
| title, after Start, no save | **SRG_0102** | "Cannot find saved data. Would you like to create new save data?" | Yes/No (Yes first) | **Yes** (Confirm) |
| title | SRG_0128 / SRG_0105 | "Checking saved data..." / "Saving content. Please do not turn off your computer." | none | closes by itself |
| title, every Start | DLC_0000 | "Checking downloadable content..." | none (0x1400) | closes by itself |
| title, a DLC problem | DLC_0001 / DLC_0004 / DLC_0100 | "Your downloadable content could not be loaded properly..." / "Cannot find your downloadable content. Settings in Customize will be returned to default." / "Some Gem Units have been formatted..." | OK | OK |
| main menu, first start | **GAM_0100** | "Welcome to Street Fighter X Tekken! In Tutorial mode, you can practice your moves and learn the basics. Start Tutorial mode?" | Yes/No (0x81201) | **No** (Back) |
| main menu, after No | GAM_0101 | "You can play Tutorial mode anytime from the Challenge menu." | OK | OK |
| main menu, once | TU1_DLG_0000 | "Added the "Simple Gem Unit Customization" feature to Versus Mode..." | OK | OK |
| main menu, DLC on | TU1_DLG_0002 | "Downloadable content is available. Downloadable content can be used only in Versus Mode." | OK | OK |
| main menu, unlocks | UNL_0018 / UNL_0001, 0017, 0004, 0021, 0005, 0006, 0007, 0008 / **UNL_0011** | a new store item / a character, Replay Analyzer, a Gem, a preset combo, Combo Editor, its detail settings, a costume, a colour / **"A new title has been unlocked..."** | OK (0x1202) | OK |

The main menu's chain is C 0x9F2A80 / S 0x9F71E0 (the main menu's enter C 0x9F3380 / S 0x9F7AE0 starts it, C 0x9F2240 /
S 0x9F69A0 waits for each box and calls it again): GAM_0100 once ever (a save flag), TU1_DLG_0000 once (a save flag
bit), TU1_DLG_0002 once when downloadable content is there, UNL_0018 while its flag is set, then one UNL per queued
unlock, then UNL_0011 while the title flag is set. Each notice clears or sets its flag in the save data and sets the
record's +0x30 to 1 (read here as "changed, save it"; that the game then saves is what §6 checks). When nothing is left it ends in C 0x9F2A30 / S 0x9F7190, which
sets the main menu's event +0x48 to 2: from then on the main menu takes input. With no notice the enter calls it at
once. `GAM_0100`'s Yes leaves for the tutorial (C 0x9F3920 checks the answer); No shows GAM_0101 and goes on.

Not answered for the player: everything else (the benchmark question `WARNBENCH*`, the DLC Yes/No questions
`DLC_0002/0005/0006`, network errors). FLOW waits for the player then, with no deadline until the main menu takes
input; after 30 s (kMainMenuMs) it logs once that it still waits (`lobby: the main menu takes no input after 30.0 s`).

## 4. What the sidecar does

- **The dialog log** (`dialog: <id>`) is on with or without fast boot (it was a fast boot aid).
- **The main menu takes input** is the hook on C 0x9F2A30 / S 0x9F7190 (usercall, eax kept): it logs
  `menu: the main menu takes input, <x> s after the start (dialogs since the last main menu: ...)`, once per main menu
  (the main menu's SceneMgr dtor clears it).
- **FLOW** presses on the main menu only when it takes input (that hook since the SceneMgr was built, no dialog busy
  at the manager, and its 300 frames to slide in). Its 30 s main menu budget counts from there.
- **The answers** (`MenuNotices.hxx`): while FLOW owns the main menu's pads (waiting for the seat, from the title on
  when the room was asked for at boot, until LIVE Battle is chosen), a known notice is answered once its box is the
  one shown and idle for 20 frames, with one press of Confirm or Back on the menu pad, again after 90 frames if it is
  still idle, three times at most (then it is the player's: `notice: ... left to the player`). The 20 frames are
  measured: in the first test PC run every press on the box's first idle frame was lost and the retry answered it;
  with the wait, one press each (§6). A player who opens the room from
  the main menu met the notices already.

## 5. The e2e save seed (deterministic saves)

Each e2e instance gets its own Documents folder (`SFXT_DOCUMENTS=instance`: `<SFXT_DATA_DIR>\documents`, SAVES.md
recipe A, done by the sidecar now), and the harness fills it before the launch from the seed
(`matrix.json` `saveSeed.dir`, `D:\sfxt-re\tmp\e2e-seeds\past-unlock` on DEV, copied to the test PC per run): a save
made by a test instance's own first start, past the save question, the tutorial question and every unlock. Every run
starts from the same bytes, so none meets a first-start notice, whatever ran before. `SFXT_SAVE_XUID` is `offline`
(one save folder, `1000100010001000`). A first start writes no `config.ini` (the game runs on its defaults, as it did
on the test PC before, which has none), so the seed is `CAPCOM\SFTK\savedata\1000100010001000\` (save.dat, LIST,
0..599) and `seed.json` (where it came from).

Making the seed: run with `-SaveSeed none` (a first start, answered by FLOW), then
`scripts\e2e\Save-E2eSeed.ps1 -Run <run>` keeps that instance's Documents (it checks that the main menu took input
and that the game saved after the notices).

## 6. Verification

Test PC only (the owner's rule), scenario `lobby-pc` (`SFXT_ROOM=host`, fast boot, FLOW), package from branch
`pkg/UNLOCK`; runs in `D:\sfxt-re\tmp\e2e-runs\20261109-unlock\` (`harness-<run>.txt`, `<run>-lobby-pc\i0\data\`).

| Run | Seed | What the log shows | Result |
|---|---|---|---|
| `fresh1` | none (first start) | SRG_0311, **SRG_0102 OK**, SRG_0105, DLC_0000, **GAM_0100 No**, GAM_0101, TU1_DLG_0000, UNL_0018, 0008, 0007, 0021, 0004, 0017, 0001 each OK; `menu: the main menu takes input, 42.8 s`; then Down, Down, Confirm and the lobby | in the Endless lobby as host 48.0 s after the room; verdict pass. Two presses per notice (the first lost), so the 20-frame wait was added |
| `seeded1` | `past-unlock` (made from `fresh1` by Save-E2eSeed.ps1; its save.dat rewritten 23 s after the first start's LIST, about when the main menu took input: the game saves once the chain ends) | only SRG_0311 and DLC_0000; `menu: the main menu takes input, 14.2 s` | lobby 20.8 s after the room; verdict pass |
| `fresh2` | none | the same notices as `fresh1`, **one press each**; the main menu takes input at 29.8 s | lobby 35.0 s after the room. The flow then failed at its last `press 0x0 x16` after the lobby picture: the harness timed out on press.txt although the sidecar took all 32 presses (`match: test press` x32, as in the passing runs): the remote press mirror, not the game |
| `fresh3` | none | the same 11 answered notices, 11 presses; the main menu takes input at 29.8 s | lobby 34.9 s after the room; verdict pass |

`UNL_0011` (the M1 run's notice) did not come on a first start: it comes later, with a save that has played online. It
is answered by the same `ID_DLG_UNL_` rule as the eight that did come.
