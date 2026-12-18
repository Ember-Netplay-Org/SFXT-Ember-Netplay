# Ember Versus: reverse engineering for a menu-free offline Versus

Status: static reverse engineering, 2026-12-03; then built and run (M3 W3, docs/design/EMBER_MATCH_FLOW.md): the
section "Corrections from the runs" at the end says what the game showed and overrides the questions above where they
differ. Every other claim is backed by a Hex-Rays decompile or disassembly in the Steam database (summarised under
each question), or marked **not verified**.

Scope: the open items of `notes/sfxt/PORT_DESIGN.md`, "Behaviour or addresses nobody has reverse engineered yet",
items 1 to 7, for option A (Ember authorises an offline Versus battle built from the room's match data). The
existing sidecar code this builds on is `src/sfxt/Match.cxx` (`ForceMatch`, `FillRequest`, `SetVersusCharas`,
`StartedHook`, `FlowRowHook`, `BattleEventHook`, `EnterVersusNow`, `PadUpdateHook`).

## 0. Method and builds

| Build | Link time | File | Used for |
|---|---|---|---|
| Steam (S) | 0x515E967B | `D:\sfxt-re\steam-unpacked\SFTK.exe.unpacked.exe` (Steamless) | IDA database `SFTK.exe.unpacked.exe.i64` (RTTI names). All decompiles below |
| Community (C) | 0x515E88D7 | `D:\sfxt-re\community\SFTK.exe` (Complete PC Fix v1.1/v1.2, sha256 13d70093...) | byte matching only; the community exe was **not** opened in IDA |

Addresses are VAs at the preferred base 0x400000, prefixed S or C as in `ADDRESSES.md`.

How each Community address was matched (the "Match" column of every table):

- **table**: the pair is already in `Build` (`System.cxx` `kBuilds`) or `OnlineBuild`/`ADDRESSES.md`.
- **sig N**: unique hit of a masked byte signature taken at the Steam address, window N bytes
  (`D:\sfxt-re\tools\port_by_signature.py`). It masks every dword that looks like an image address and the rel32
  of `E8`/`E9`/`0F 8x`. The tool reproduces eight existing `Build` pairs by unique hit (versusRequestCreate,
  versusBattleEvent, sceneMgrCtor, versusCharaFinished, matchSeed, requestBegin, requestSetChara, charaInit), and
  `compare_at.py` scores two more at 1.00/1.00 (versusStarted, versusCreated).
- **cmp a/b**: the signature was ambiguous or too short, so a candidate at the neighbouring functions' delta was
  scored with `D:\sfxt-re\tools\compare_at.py`: share of unmasked bytes that agree over the first 64 / 160 bytes.
  1.00/1.00 means the same code. One unique signature hit was rejected this way (Versus window vf45: the 48-byte
  hit C 0x8E6090 is unrelated code; the delta candidate scores 1.00/1.00).
- **slot**: a vftable found by searching the data for a pointer to a matched function at the same slot.
- **data**: a unique byte pattern of a data table.

The struct offsets below are read from Steam code. FRaccie's note in `Sfxt.hxx` ("the builds share code and
struct layouts") and every pair matched here (the matched functions agree byte for byte apart from addresses)
support using the same offsets for Community.

### 0.1 New addresses

| What | S | C | Match |
|---|---|---|---|
| VersusMode: create the Versus Request from the options (`Build::versusRequestCreate`) | 0x9A9330 | 0x9A4A80 | table, sig 32 |
| Battle rules (group 0) defaults ctor (usercall eax = rules) | 0x4257C0 | 0x425450 | sig 16 |
| `Battle::Setting` ctor (the Request's data, 0x194 bytes) | 0xBE2F00 | 0xBDE2F0 | sig 48 |
| `Battle::Request` ctor (fastcall ecx side-1 players, edx side-2 players; stack request, 7) | 0x817E80 | 0x812C80 | cmp 1.00/1.00 |
| Option index tables: rounds {1,3,5,7}, timer {1800,3600,5940,-2}, CPU level {0..7}, team mode {0,1,0,0} | 0xE096B4, 0xE096C4, 0xE096D4, 0xE096F4 | 0xE0468C, 0xE0469C, 0xE046AC, 0xE046CC | data (64 B; first of two identical copies in each exe) |
| Setting +0x104 defaults (128 B) | 0xF8A718 | 0xF84718 | data (128 B, unique) |
| Online request builders (rounds and timer from the session criteria) | 0xA7EA60, 0xA9EA60 | 0xA7A2D0, 0xA9A2D0 | table (C); S by sig 24 / 48 from C |
| UI EmRandom getter (time-seeded; Setting +0x70 comes from it) | 0x7D7160 | 0x7D2540 | cmp 0.98/1.00 |
| UI EmRandom object (seed at +4 = `globalRngSeeds[0]`) | 0x1331990 | 0x132B768 | table (`globalRngSeeds[0]` - 4) |
| "Display is wide" check (display mode 2/3, or aspect >= 1.5556) | 0x7D6FB0 | 0x7D2390 | cmp 0.94/0.99 |
| Device-per-slot list getter (root vf41; 4 ints, -1 = none) | 0x447890 | 0x447770 | sig 384 |
| Game options object getter (save manager +0x08) / option data getter (+0x68) | 0x447A20 / 0x412010 | 0x447900 / 0x412CA0 | sig 16 / sig 16 (**not verified**: tiny functions) |
| Save data manager getter | 0x408940 | 0x4089B0 | table (`OnlineBuild::saveDataManager`) |
| CharaSelect `Created` handler (calls create-request, then Transit Next) | 0x9A9C10 | 0x9A5360 | sig 64 |
| Main menu `SceneMgr::OnMenu` (thiscall SceneMgr; kind, value, transit) | 0x9F7E70 | 0x9F3710 | sig 64 |
| Main menu transit names (index -> "Back", "Arcade", "Versus", ...) | 0x9F6190 | 0x9F1A30 | sig 16 |
| `MainMenu::MenuWndImplVersus` vf47 (confirm) | 0xB32610 | 0xB2DA40 | cmp 0.96/1.00 |
| `MainMenu::MenuWndImplVersus` vf45 (option rows) | 0xB32750 | 0xB2DB80 | cmp 1.00/1.00 |
| `MainMenu::MenuWndImplTop` vf47 (confirm) | 0xB382C0 | 0xB33880 | table (ONLINE_FLOW 2.1) |
| `VersusMode::ModeEvent` ctor | 0x9A8910 | 0x9A4060 | sig 64 |
| `VersusMode::ModeEvent` vf1_o16 (registers the message handlers and states) | 0x9AA130 | 0x9A5880 | sig 192 |
| ModeEvent "End" handler (Transit Back, finish) | 0x9A8200 | 0x9A3950 | cmp 1.00/0.98 |
| ModeEvent `BattleEvent::Finished` handler (carry-over copy) | 0x9A8BD0 | 0x9A4320 | sig 48 |
| `VersusMode::BattleEvent` ctor | 0x9ABC30 | 0x9A7380 | cmp 1.00/1.00 |
| `VersusMode::BattleEvent` vf1_o16 (Created: builds the result menu) | 0x9AB9D0 | 0x9A7120 | cmp 0.96/1.00 |
| `VersusMode::BattleEvent` vf5_o16 (registers the UPDATE task) | 0x9AC3E0 | 0x9A7B30 | cmp 0.96/1.00 |
| BattleEvent UPDATE task (per frame; thiscall BattleEvent, a2) | 0x9ABF60 | 0x9A76B0 | sig 96 |
| BattleEvent result task (`Build::versusBattleEvent`) | 0x9ABDA0 | 0x9A74F0 | table |
| Result menu "every window decided" (usercall eax = Result::Menu) | 0x9A7560 | 0x9A2CB0 | sig 16 |
| `VersusMode::PauseMenu::Menu` ctor | 0x9A48B0 | 0x9A0000 | cmp 1.00/1.00 |
| `VersusMode::PauseMenu::Menu` primary vftable | 0xE25F14 | 0xE20EDC | slot (slot 14) |
| PauseMenu::Menu vf14 (`mov eax,[ecx+44h]`: the decided choice) | 0x9A3E50 | 0x99F5A0 | sig 24 |
| PauseMenu::Menu vf1_o28 (item selected) | 0x9A44E0 | 0x99FC30 | sig 96 |
| PauseMenu::Menu confirm-dialog poll (+0x44 = +0x48 on Yes) | 0x9A4370 | 0x99FAC0 | sig 96 |
| `ProdGameRoot` vf0 (a child finished: Transit Next / Prev / Back) | 0xB3AB90 | 0xB35FE0 | sig 64 |
| Root abort of its child / root Launch (`OnlineBuild::rootAbort`, `rootLaunch`) | 0xBAC790 / 0xBAC870 | 0xBA7B70 / 0xBA7C50 | table (C); S by cmp 1.00/1.00 |

The Steam column of every HOOKS field other than these two (`flowManager`, `rootVftable`, `sharedRelease`,
`flowEmptyRow`) stays unported; nothing below needs them on Steam except the optional root launch of Q3.

### 0.2 Object layouts used below (S decompile, same in C)

| Object | Offset | Meaning | Evidence |
|---|---|---|---|
| `VersusMode::ModeEvent` | +0xD0 | shared_ptr `Battle::Request` (`Match.cxx` `kRequest`) | create-request writes `a1 + 208` |
| | +0xD8 | VS screen's character list (`kCharaList`) | as Match.cxx |
| | +0xE8, +0x134 | two 76-byte per-side carry-over blocks, zeroed by the ctor | ctor S 0x9A8910 (`a1 + 58`, 2 x 19 dwords) |
| `VersusMode::BattleEvent` | +0x98 | the battle (vf9 = finished, vf19 = Progress) | UPDATE task `this[38]` |
| | +0xA0 | `Result::Menu` (`Match.cxx`: windows +0x4/+0xC, choices +0x14/+0x18) | vf1_o16 `this + 144` (this = +0x10) |
| | +0xB0 | `PauseMenu::Menu` | UPDATE task `this[44]`, vtable slot 14 |
| `PauseMenu::Menu` (0xA8 bytes) | +0x44 | decided choice: -1 none, 0 Customize, 1 Character Select, 2 Main Menu (Terminal) | ctor, vf2, vf12 reset it to -1; vf14 returns it |
| | +0x48 | pending choice (items 5/6/7 -> 0/1/2), copied to +0x44 when the confirm box answers Yes | vf1_o28, confirm poll |
| | +0x4C | the confirm box's handle (`ID_DLG_GAM_0600/0601/0602`) | vf1_o28 |
| Game options (save manager +0x08) | +0x30 | dirty flag | Versus window vf45 |
| | +0x34 / +0x38 / +0x3C / +0x40 | Versus rounds index / timer index / CPU level / team mode | Versus window vf45 rows 1 / 7 / 13 / 23 |
| Option data (save manager +0x68) | +0xB4 | `OptionPart::ScreenSettings` (vftable, then +4 int, +8 int, +0xC byte, +0x10 byte, +0x14/+0x18/+0x1C bytes, +0x20/+0x24 ints) | create-request; ScreenSettings vf1/vf2 serializers |
| | +0xDC, +0xF4 | `OptionPart::SoundSettings`; its per-character vector (voice) | CharaSelect Finished S 0x9A8D00 |

## Q1. Rounds, timer, and every Setting field with a machine-local source

### Findings

The Versus Request is created by **S 0x9A9330 / C 0x9A4A80** (`versusRequestCreate`, which `FillRequest` already
calls first). Decompile, in order:

1. Reads the device-per-slot list (root vf41, 4 ints, -1 = no device; S 0x447890).
2. Takes the game options object (save manager +0x08) and computes players per side: 2 when
   `teamMode[opt+0x40] == 1`, else 1, or 2 when a side's two slots hold two different devices.
3. Constructs the Request (S 0x817E80 -> Setting ctor S 0xBE2F00 sized by those counts).
4. Group 0 (rules, 0x54 bytes at Setting +0x00): starts from the defaults (S 0x4257C0) and writes:

```c
rules[2] = rounds[opt[13]];            // +0x08  table S 0xE096B4 {1,3,5,7}       opt+0x34
rules[3] = timer [opt[14]];            // +0x0C  table S 0xE096C4 {1800,3600,5940,-2} opt+0x38
rules[1] = cpu   [opt[15]];            // +0x04  table S 0xE096D4 {0..7}           opt+0x3C
rules[0] = 1;                          // +0x00  (default -1)
rules[6] = team  [opt[16]] == 1;       // +0x18  table S 0xE096F4 {0,1,0,0}        opt+0x40
Begin(0); memcpy(data, rules, 0x54); Commit(0);
```

5. Group 3 (players, `data+0x84`, 96 bytes each): one record per player with type 0 human / 2 CPU, the device
   from the list (5 when nobody has one) and the CPU level.
6. Group 7 (screen) from `ScreenSettings`.
7. The two per-side 0x304-byte records at `data+0x74` get the 76-byte blocks at ModeEvent+0xE8.

The online builders confirm the same rules fields. S 0xA7EA60 (= C 0xA7A2D0) constructs a Setting and writes
+0x00 = 1, +0x08 = {1,3,5,7} from criteria [3], +0x0C = {1800,3600,5940} from criteria [2], +0x18 = 0 and
+0x28 = 0. ADDRESSES.md's description matches field for field.

**Encodings.**
- **Rounds** (+0x08) is the round count as the menu shows it: 1, 3, 5 or 7 (default 3). Whether the battle treats
  it as "best of n", so wins needed = (n + 1) / 2, is **not verified**. It is the value the online path also
  writes.
- **Timer** (+0x0C) is in frames: 1800, 3600 or 5940 (30/60/99 s, default 5940); -2 is the menu's fourth entry
  (infinite).
- Wrong values are not rejected by anything seen: the battle simply reads the dwords.

Defaults the ctor writes and nothing in the Versus path changes (constants, same on every machine):
- +0x10 = 0, +0x14 = 1
- +0x1C..+0x24 = 0
- +0x28 = -1, +0x2C = -1, +0x30 = 15
- +0x34..+0x44 = 0
- +0x48 = 5
- +0x4C/+0x50 = 0

### Every Setting field with a machine-local source

The Setting is `RequestData` (Request +4). Offsets are into it. "Today" means `ForceMatch` + `FillRequest` +
`StartedHook` as they are in `Match.cxx`.

| Setting field | Written by | Source | Local? | Today | Needed |
|---|---|---|---|---|---|
| +0x04 CPU level | create-request | options +0x3C (Versus window) | yes | as the save | force 3 (the default); no CPU player exists after `StartedHook`, but the dword is part of the Setting |
| +0x08 rounds | create-request | options +0x34 | yes | as the save | room value |
| +0x0C timer | create-request | options +0x38 | yes | as the save | room value |
| +0x18 two humans per side | create-request | options +0x40 | yes | as the save | force 0 |
| +0x70 seed base | Setting ctor S 0xBE2F00 | `UiEmRandom_Get()->vf3()`: the UI EmRandom (S 0x1331990), seeded with `_time64` on first use | yes (time) | `MatchSeedHook` overwrites X+0x70 with 0x5EED0000 while `g_ggpo` is set (X is this Setting's copy: "fighter seed base") | room seed, written in `FillRequest`, so it does not depend on `g_ggpo` timing |
| +0x74 per-side records (0x304) +0x34..+0x7F | create-request | ModeEvent +0xE8/+0x134: zero from the ctor, then after every battle copied back from the battle's Setting (`BattleEvent::Finished`, S 0x9A8BD0) | only across Rematch / Character Select in one VersusMode | fresh VersusMode each room match: zero | keep "back to the main menu after every match": then always zero |
| +0x74 records +0x18, +0x300 | nobody (heap) | uninitialised | yes | `StartedHook` zeroes them | keep |
| +0x84 players: count per side | Request ctor | device list + options +0x40 | yes | not normalised | force 1 per side (see "Sidecar change") |
| +0x84 players: type, device | create-request | device list | yes | `StartedHook` (all human, device = index) | keep |
| +0x94 chara info (0xB0 each) | `FillRequest` | the room's picks | no | deterministic; +0x5A/+0x68 zeroed by `StartedHook` | keep (gems: Q2) |
| +0x94 chara +0x18 voice | game's select only (per-character `SoundSettings` vector) | local options | yes on the game's own path | `WriteFighters` writes the launch's voice (`game/VoiceOptions` reads the local option; the seat carries it) | the launch's voice on both machines: each player's own choice, never this machine's for both |
| +0xA4 stage (16 B) | `FillRequest` | room stage + floor | no | deterministic | keep; see below: +0xB0 is the floor-change gate |
| +0xB4 BGM | `FillRequest` | stage BGM table lookup (S 0x450320: plain search, no random) | no | deterministic | keep |
| +0xB8, +0xBC | create-request group 7 | `ScreenSettings` +0x18, +0x1C (bytes) | yes | as the save | force constants |
| +0xC0, +0xC4 | create-request group 7 | `ScreenSettings` +0x04 (-100) and +0x08 (+100) unless the display is wide (S 0x7D6FB0: display mode 2/3 or window aspect >= 1.5556) | yes (save **and** window aspect) | as the save and window | **each machine its own** (2026-12-04): its one reader is the HUD cockpit's bar placement (S 0x84B800, "_y" of two root clips and a 1280x106 rect at +0xC4 + 570); no simulation reader in the Steam corpus; left out of the Setting comparison (`setting::kOwnScreen`) |
| +0xC8..+0xD0, +0xD4 string, +0xF0, +0xF4 vector | create-request group 7 | zero / empty | no | | |
| +0x104..+0x183 | Setting ctor; create-request again | table S 0xF8A718 / C 0xF84718; when `ScreenSettings` +0x0C is non-zero, dword [16] (+0x144) becomes 1 | yes (one dword) | as the save | force the table as copied (dword [16] = 0) |

Two more observations:

- What the battle does with group 7 and +0x104 (camera, HUD or simulation) is **not verified**. They come from
  the "screen" options and the window aspect, so two machines with different windows build different bytes.
  Forcing them costs a few writes. Proving them presentation-only would take a full trace of the battle's reads.
- The players-per-side count is a real hazard. A machine where two devices were last assigned to one side (two
  pads used in an earlier local Versus), or whose team-mode option is 1, builds three or four player records,
  and its battle has a different shape. `StartedHook` makes those players human but does not change their
  number.

**Confidence.**
- Rules offsets and encodings, the seed source, the group 7 sources and the player count: high (decompile, plus
  the online builder writing the same fields).
- Sim relevance of group 7 / +0x104: not verified.

### Sidecar change (Q1)

- In `FillRequest`, after `g_requestCreate`, write the room's rules through the existing `Begin`/`Commit`
  helpers. The groups follow `Begin(0)` and `Begin(7)` as the game does:
  - group 0: +0x04 = 3, +0x08 = rounds, +0x0C = timer frames, +0x18 = 0.
  - group 7: +0xB8 = +0xBC = 0, and the +0x104 block copied from the table. (+0xC0 / +0xC4 were in this plan too;
    as built they stay each machine's own: the group 7 row of the Setting table above.)
  - +0x70 = the room seed.
  About 30 lines. No new `Build` fields for the offsets. Optionally one field `settingDefaults` (S 0xF8A718 /
  C 0xF84718) for the table, or a 128-byte constant in the source.
- Player count: detour the device-list getter (S 0x447890 / C 0x447770, new field `deviceSlots`) while
  `FillRequest` runs, to return a static {0, 0, 1, 1}. That gives one player per side, and the team mode reads
  as 0 when +0x40 is also forced. The other way is to write options +0x40 = 0 and restore it around
  `g_requestCreate`. That touches the save object, so prefer the detour. About 25 lines. Then assert
  `(data+0x84 end - begin) / 96 == 2` and refuse the match otherwise.
- `MatchSeedHook` then only logs and checks; the seed no longer depends on `g_ggpo` being set before MatchStart.
- Rounds and timer go into the room protocol as the catalog's {1,3,5,7} x {30,60,99} and are encoded here.

### Cheapest check (Q1)

Two community copies on the laptop. Before the run, set copy B's own Versus options to 5 rounds, 60 s, CPU level 8,
2-on-2, and run it in a 4:3 window while copy A runs 16:9.
- `SFXT_FORCE_PICKS` match with room rounds 3 and timer 30 s.
- Pass:
  - `LogSetting`'s `setting: +0x00` lines agree on both copies and show `03000000` at +0x08 and `08070000`
    (1800) at +0x0C.
  - The `+0xb8` and `+0x104` lines agree.
  - A new log line `match: players per side 1/1` appears on both.
  - A screenshot shows the round timer at 30.

## Q2. Gems: what "no gems" is

### Findings

Chara info layout, from the ctor (S 0x4252F0 = `charaInit`) and the game's own `CharaSelectEvent::Finished`
handler (S 0x9A8D00 = `versusCharaFinished`), which fills it from a select slot:

| Offset | Field | Game's select writes | `FillRequest` writes |
|---|---|---|---|
| +0x00 | character code (via `charaCode`) | slot code | room pick |
| +0x04 / +0x08 | costume / colour | slot +0x1C / +0x20 | room pick |
| +0x0C | slot +0x4C | | 1 |
| +0x10 / +0x14 | slot +0x54 / +0x58 | | 0 (ctor) |
| +0x18 | per-character voice from the local `SoundSettings` vector | local option | the launch's voice (the seat carries it) |
| +0x1C | partner flag (`slot+0x5C == 0`) | | `slot & 1` |
| +0x20 / +0x24 | 0xFFFF0000 (ctor) | | ctor |
| +0x28..+0x4F | 40 bytes of costume customisation (slot +0x24..+0x4B); also the "custom data" `SetVersusCharas` hands the VS screen | slot | 0 (ctor) |
| **+0x50..+0x59** | **five int16 gem ids, -1 = empty slot** | from `GemSettingWnd`'s chosen set (S 0xAF2470), else from the slot's gem unit (S 0x94F2E0/0x94F050); entries without a valid gem stay -1 | -1 x 5 (ctor) |
| +0x5A | padding, uninitialised by the ctor | | zeroed by `StartedHook` |
| +0x5C..+0x64, +0x6C..+0xA3 | zero (ctor) | | ctor |
| +0x68 | uninitialised by the ctor | | zeroed by `StartedHook` |

The design's "chara info +0x28 gem units" is the customisation block. **The gems are the five words at +0x50.**

### "Gems off" is deterministic

**"No gems" is five 0xFFFF words**, the ctor's default.
- The game produces the same value for a fighter with no gem set: its loop writes only valid ids and leaves -1
  otherwise.
- `FillRequest` never touches +0x50, so both machines build identical chara info. With +0x18 also 0, that holds
  whatever their gem and sound options are.
- That the battle accepts an all-empty loadout is shown by the game's own path, which yields it for an empty gem
  unit. Runtime: FRaccie's forced-Versus lab runs used exactly this Request (`FillRequest` predates the pivot).
  Not re-run here.

**Confidence.**
- Layout of +0x00..+0x1C and +0x50: high (both writers decompiled).
- Gem semantics of +0x50: high on structure. The names come from the RTTI `GemSettingWnd`/`GemCheckMenu` classes
  feeding it.
- Accepted at runtime: FRaccie's lab runs, not verified by me.

### Sidecar change (Q2)

None for "gems off". A later gem option writes five ids at +0x50, from the room's pick (`handicap` = gem set in
PORT_DESIGN's codec), after `g_charaInit`. About 10 lines plus a gem id table.

### Cheapest check (Q2)

On copy B, equip a gem unit on the picked character in Customize first. Add a log line of each chara's
+0x50..+0x59 in `LogSetting`. Pass: `ffff` x 5 for all four slots on both copies, and no gem activation effect on
the HUD (screenshot).

## Q3. Entering Versus without pad presses

### How the main menu starts Versus

The path, all S (decompile):

1. **Top window confirm** (`MenuWndImplTop::vf47`, S 0xB382C0 / C 0xB33880) case 1 (Versus) calls the window's
   menu functor twice: `OnMenu(8, -1, -1)` then `OnMenu(1, 2, -1)`. That opens the Versus window (window 2). It
   does not start the mode. The top window's busy flag +0x1F0 (`Build::topMenuBusy`) is set first.
2. **Versus window.**
   - `MenuWndImplVersus::vf45` (S 0xB32750 / C 0xB2DB80) edits rows 1, 7, 13, 23: options +0x34 rounds, +0x38
     timer, +0x3C CPU level, +0x40 team mode, then sets the dirty flag +0x30.
   - Its confirm, vf47 (S 0xB32610 / C 0xB2DA40), on any of rows 0, 6, 12, 22 calls:

```c
functor(ctx, 8, -1, -1);          // close effects
functor(ctx, 3, 14, 2);           // kind 3, window 14, transit index 2
sub_7F2B50(row);                  // remembers the cursor (save data)
```

3. **The functor** is a `std::function` bound in `MainMenuEvent::Created` (S 0x443F90 and S 0x4446F0, two of the
   eight variants). Its thunk (S 0x4468B0) calls **`SceneMgr::OnMenu`** (S 0x9F7E70 / C 0x9F3710).
   - Its `this` is the main menu's SceneMgr: the object FRaccie's `SceneMgrCtorHook` already records
     (`g_sceneMgr`; MainMenuEvent +0xB0 holds it).
   - Its signature: `void __thiscall OnMenu(SceneMgr*, int kind, unsigned value, unsigned transit)`.
4. **OnMenu**, kind 3:
   - `SceneMgr+8 = value`.
   - The menu's 3D scene fades (S 0x9F68C0, S 0x9F70E0).
   - Then `listener(SceneMgr+0x4C)->vf0(std::string(TransitName(transit)))`. `TransitName` (S 0x9F6190) maps
     2 to "Versus" (0 "Back", 1 "Arcade", 3 "Network", 4 "Training", ...).
   - The listener is MainMenuEvent +0xAC (set in the same `Created`). It Transits the MainMenu event:
     `MainMenu Transit Versus`, the row whose target is VersusMode. `FlowRowHook` logs it.
5. **VersusMode.**
   - Its ModeEvent::vf1_o16 (S 0x9AA130) registers the handlers `CharaSelectEvent::Created` (S 0x9A9C10:
     create the Request, Transit Next), `::Finished` (S 0x9A8D00), `StageSelectEvent::Finished` (S 0x9A8A70),
     `VersusEvent::Created` (S 0x9A7EE0), `::Started` (S 0x9A9D00), `BattleEvent::Created` (S 0x9A7FB0),
     `::Finished` (S 0x9A8BD0), "End" (S 0x9A8200), "Customize".
   - It registers the states VersusCharaSelect, VersusStageSelect, VersusVersus, VersusBattle, Terminal and
     TransitionCustomize, then Launches "Init".
   - `FlowRowHook` already turns `VersusMode Init` into the stage select's Next row (the VS screen), and
     `VersusCreatedHook` fills the Request.

So the menu-free start is **`OnMenu(sceneMgr, 8, -1, -1); OnMenu(sceneMgr, 3, 14, 2);`**, exactly what the Versus
window's confirm does, followed by the existing forced-match hooks.

**Preconditions** (from the callers):
- The main menu's SceneMgr is alive (`g_sceneMgr`).
- Its listener SceneMgr +0x4C is non-null (bound only by the two `Created` variants above; read it before the
  call).
- The main menu takes input: `g_mainMenuTakesInput`, which is `mainMenuReady`.
- No dialog is up (`ReadDialogs().busy == false`).
- The top window is not busy: `*(topWindow + topMenuBusy) == 0`. The `Match.cxx` online-item case already uses
  that flag. Set it to 1 before the call, as vf47 does, so a player's own confirm on the same frame cannot start
  a second transition.

The calls must run on the thread that runs the menu's update. That thread is **not verified**: `PadUpdateHook`'s
thread is the one the menus read pads from, and FRaccie's presses work there, but `Match.cxx` notes that
`DialogOpen`/`mainMenuReady` may run on another.

**FRaccie's black screen.** `Match.cxx` ~683 says "sending Versus through SceneMgr::OnMenu as the Versus window
does left a black screen". It does not say which arguments or from which state. Two differences from the game's
own path could explain it, both **not verified**:
- The game calls kind 3 only while the Versus window (window 2) is the open one.
- The game always sends kind 8 first.

The safe sequence therefore replays both windows:
- **Frame N:** `OnMenu(8, -1, -1); OnMenu(1, 2, -1);` opens the Versus window, as the top window does.
- **About 30 frames later**, once the window has slid in: `OnMenu(8, -1, -1); OnMenu(3, 14, 2);`.

Each step is logged and gated on the previous one's `flow:` line or on SceneMgr +8.

**From the title.** HOOKS' direct launch (`LobbyCalls.cxx` `Launch`) is a root abort plus
`rootLaunch(root, &out, "Invitation", 1)`, with `FlowRowHook` answering the `Launch Invitation` lookup with
another row. The same mechanism can start VersusMode from any scene: answer with the `MainMenu Transit Versus` row
(`Row{"Versus", "MainMenu", "Transit"}` in `lobby::Row`'s message/state/kind order, checked with
`FlowRowExists`). Not recommended before the main menu:
- The title's Start press is what loads the save and signs the user in (FAST_BOOT.md H2). A Versus launched from
  the title runs on default options and an unloaded save.
- Fast boot already reaches the main menu in a few seconds.

The Steam root abort/launch are S 0xBAC790 / 0xBAC870 (cmp 1.00). The root pointer comes from `flowManager`, which
is not ported to Steam.

**Confidence.**
- The call chain and arguments: high (decompile of every step).
- That the two-step call shows no black screen: not verified.

### Sidecar change (Q3)

- New `Build` field `sceneMgrOnMenu` (S 0x9F7E70 / C 0x9F3710).
- `EnterVersusNow`'s cursor walk and the 20-frame confirm presses (`g_driving` for the main menu) go. In their
  place, a small state machine in `MenuFlow`: Idle -> OpenVersusWindow -> WaitSlide (30 frames) -> Confirm ->
  WaitFlow (`VersusMode Launch Init` seen) -> Done, with a 10 s timeout that logs and gives up.
- About 60 lines, replacing about 40.
- The select-screen confirm driving (`GetLastCharaHook`, `g_confirm`) stays only as the fallback if the flow skip
  ever misses.

### Cheapest check (Q3)

`SFXT_PAD_LOG=1` on one copy, room match armed at the main menu. Pass:
- The log shows `flow: MainMenu Transit Versus`, then `match: VersusMode Init skips the select screens`, then
  `match: request filled without the select screens`.
- No `pad 0:` line between the arm and the battle start.
- A screenshot at the VS screen, with no black frame lasting more than 2 s.

## Q4. Leaving after the result

### Findings

Who decides what happens after a Versus battle:

**The UPDATE task (S 0x9ABF60 / C 0x9A76B0).** `BattleEvent::vf5_o16` registers it as the BattleEvent's per-frame
"UPDATE" task (S 0x9AC3E0). Every frame:

```c
switch (pauseMenu(+0xB0)->vf14())            // PauseMenu::Menu +0x44
  case 0: Transit("Customize");   vf8(0); task = none; return;
  case 1: Transit("CharaSelect"); vf8(0); task = none; return;
  case 2: Transit("Terminal");    vf8(0); task = none; return;   // Main Menu
if (battle(+0x98)->vf9()) {                  // the battle has finished
  if (*(battle->vf19() + 0x59C) == 1) fade "FadeOut_Sumi";
  open Result::Menu (+0xA0) (S 0x9A7B30); task = result task (S 0x9ABDA0);
}
```

**The result task (S 0x9ABDA0 = `Build::versusBattleEvent`, `BattleEventHook`).** Once every window decided
(S 0x9A7560), it takes the larger of the choices +0x14/+0x18:
- 0 Rematch: task S 0x9AC670.
- 1: Transit "CharaSelect".
- 2: Transit "Terminal". This is "Main Menu".

**"Terminal".** It is a VersusMode state. The ModeEvent's "End" handler (S 0x9A8200: Transit "Back", vf8(0)) ends
the mode. `ProdGameRoot::vf0` (S 0xB3AB90) then takes the finished mode with Transit "Back" (the "Back" branch for
the mode names it lists). The return to the main menu is the game's own, the same as the result menu's Main Menu.
That "Terminal" posts "End" is **not verified** (the Terminal state's class was not opened). The `flow:` lines of
one run settle it.

**Win pose and result screen.**
- The win pose is part of the battle: `vf9` turns true only after it.
- The result screen is the Result::Menu, opened only by the UPDATE task.
- So:
  - **Keep the win pose, skip the result menu.** When `battle->vf9()` is true and the room's result is final,
    write `PauseMenu+0x44 = 2` before the UPDATE task runs. Its first check then transits Terminal, and the
    result menu is never created.
  - **Skip the win pose too.** Write `+0x44 = 2` as soon as the result is confirmed. The battle is cut where it
    stands, as the pause menu's Main Menu cuts it.
  - Nothing requires the win pose to play. That a cut during the KO slow-down looks clean is **not verified**.

What `BattleEventHook` knows (layout +0x14/+0x18) is right but is the second-best place: by the time it runs, the
menu exists and has been drawn for a frame.

**Confidence.**
- Task logic and offsets: high (decompile, vftable slot).
- The Terminal -> main menu chain: medium (the last link is from the root's handler, not traced through the
  Terminal state).

### Sidecar change (Q4)

- New `Build` field `battleUpdateTask` (S 0x9ABF60 / C 0x9A76B0).
- Optional `pauseMenuVftable` (S 0xE25F14 / C 0xE20EDC) to check the object before writing.
- Constants: BattleEvent +0x98 battle, +0xB0 pause menu, PauseMenu +0x44.
- A detour of the task: when a room match is armed, the confirmed result is final (`NetplayBattle`'s result on a
  confirmed frame), and `battle->vf9()` is true, write +0x44 = 2, log `match: result final, Terminal`, then call
  the original.
- About 40 lines. `BattleEventHook`'s Change Character driving and `g_resultHeld` go away for room matches.

### Cheapest check (Q4)

One room match of 1 round at 30 s on two copies. Pass:
- Both logs show `flow: VersusBattle Transit Terminal` (or the Terminal state's own line), then
  `menu: the main menu takes input`.
- No `dialog:` line and no result-menu frame in a 10 fps screenshot burst.
- The win pose is visible in the burst.

## Q5. Leaving mid-fight

### Findings

The pause menu's Main Menu is the game's own mid-fight exit:
- `PauseMenu::Menu::vf1_o28` (S 0x9A44E0) maps items 5, 6, 7 to the pending choice 0, 1, 2 (+0x48) and opens a
  Yes/No box (`ID_DLG_GAM_0600/0601/0602`, handle at +0x4C).
- The confirm poll (S 0x9A4370) copies +0x48 to +0x44 on Yes and closes the menu.
- The next UPDATE task tick transits Terminal, as in Q4.

So **writing `PauseMenu+0x44 = 2` on the game thread ends a running Versus battle to the main menu** by the same
route. No pause, no box, no pad.

The online path's `EndBattleNoContest` (OnlineBattle.cxx ~273) has no offline equivalent and is not needed:
- It marks Progress decided with winner -1 and asks the scene flow to leave, which suits EndlessBattle's own end
  task.
- In Versus, a decided Progress only leads to the result menu (Q4), which would then need the same write anyway.

Order for a peer lost or an abort:
1. RollbackSession `Abort` (the library's latch): no further `ggpo_advance_frame` and no save/load callbacks.
2. Restore the live state if a rollback was in flight (the existing `RestoreFrame` path keeps the newest).
3. Write +0x44 = 2.
4. Close the GGPO session when the BattleEvent's scene is gone (`BattleEvent` dtor or the main menu's SceneMgr
   ctor).

The battle's own frame loop must keep running for that one tick so the UPDATE task can act.

**Confidence.**
- Mechanism: high (decompile of the menu, the poll and the task).
- That the transit tears a battle down cleanly at any frame (mid-hitstop, mid-super): the pause menu does it at
  any frame, but that is only as safe as the paused state it normally runs from. **Not verified** for a
  non-paused battle.

### Sidecar change (Q5)

Shares Q4's detour and constants: one function `LeaveBattle(reason)` that sets a flag the task detour turns into
the write. About 15 more lines. The library's `AbortLatch` drives it.

### Cheapest check (Q5)

Two copies in a room battle; `kill -9` copy B mid-round. Pass:
- Copy A logs the peer loss.
- Then, within the disconnect tolerance, it logs `match: leave mid-fight (peer lost), Terminal`,
  `flow: VersusBattle Transit Terminal` and `menu: the main menu takes input`.
- Copy A keeps running for 60 s after with no crash line.

Second case: a room Leave on copy A during the round. Both reach the main menu.

## Q6. Pause and other menus in a Versus battle

### Findings

- **Pause.**
  - The Versus pause menu is `PauseMenu::Menu`, created with the BattleEvent (ctor S 0x9A48B0). It is also the
    battle's `Battle::ISceneListener` (+4), so the battle scene opens it on its pause request.
  - Its items (vf1_o28): 1 calls S 0x8F0410 (**guess**: resume), 2 Controller Settings, 3 Command List, 4 Gem
    Check, 5/6/7 the three exits.
  - `Match.cxx` ~673-677 strips Start (0x4000) from the menu pad entries (held, pressed, repeat) during a netplay
    battle. FRaccie's logs show that this stopped the one-sided pause.
  - Which input the battle's pause request reads (the menu pad entries or the battle input) was **not traced
    statically**. The empirical fix stands.
  - Traced 2026-12-18 (decompile corpus): the pause menu's closed step (S 0x9A4A80 / C 0x9A01D0, called by
    `PauseMenu::Menu` vf3 while Menu +0x4C is 0) reads Start from the menu pads (C 0x529C80), and for player 0 also
    from any listed device (C 0x7C81A0: the keyboard's devices too) and the system UI flag (C 0x11C161F). It opens the
    menu and sets the player's pause bit through DirectorMediator vf20 (System +0x54 [5]), which stops the battle's
    substeps. The mask covers only the first source: EMBER-217 and EMBER-219 (one player's keyboard Start held their
    copy 4 to 21 frames). MenuFlow no longer runs that step in an Ember battle (`menu.pauseOpen`).
  - Laptop A/B 2026-12-18 (two-copy dev mesh, bots): the keyboard's pause key is Escape (the default keyboard device's
    slot 15 asks key 27), not Enter. Escape held 350 ms on one copy 10 s into the fight froze that copy's checkpoint
    hash from frame 1890 while the other finished (274 of 336 checkpoints differ); with the step skipped the same press
    left all 336 equal, also when pressed during the intro.
- **Result menu.** Handled by Q4: never created.
- **Controller disconnect.** No in-battle dialog or auto-pause was found. The only "disconnected" string is the
  options screen's `ID_OPT_CNT_BIND_DEVICE_DISCONNECTED`. **Not verified** at runtime (pull a pad on the desktop
  build).
- **Join-in / "press start" and attract demo.** Versus has no join-in path (players are fixed by the Request).
  The title's attract countdown is frozen by fast boot. The main menu has no idle timeout in the code read.
- **Other in-battle dialogs.** The save request (`Build::saveRequest`; FRaccie holds saves until the result) and
  the integrity check failure (`integrityCheck`) can show boxes. Both are outside the battle frame loop and
  already handled.

### Sidecar change (Q6)

- Keep the Start mask.
- Belt and braces: in the Q4 task detour, if `PauseMenu+0x48 != -1` (a pause item was chosen), log it and treat it
  as a local Leave. A pause that somehow opened can then only end in the room's own Leave. About 5 lines.
- Hold all menu pads during a room battle (`HoldMenuPads(true)` from Versus start to the main menu), except what
  GGPO reads from `readPads`. That needs `readPads` to read the device state rather than the menu entries:
  **not verified**, so test first with the Start mask alone.

### Cheapest check (Q6)

During a room battle, press Start (pad and Enter) on copy A for 3 s. Pass:
- No `dialog:` line.
- Copy B's checksum lines keep matching.
- A screenshot shows no pause menu.

## Q7. Globals that change simulated state (BuildId)

### Findings

- **Voice language.**
  - `net/VoiceLanguage.hxx` already has it: language.cfg, else the registry.
  - The sim reads the cached language (C 0x132EAD4 via 0x795AB0) in the voice event 0x8AAFE0, and the stub cue
    lengths differ by language.
  - The relevant bit is Japanese vs not. Unchanged here.
- **Per-character voice** (chara info +0x18, the local `SoundSettings` vector). `game/VoiceOptions` reads it for
  each seat's fighters, the seat's payload carries both choices (SfxtPick), and `fill::WriteFighters` writes them into
  the Request on both machines (the same writer for Versus and Training). Part of the forced set through
  `kVersusSettingFormat` (`versus-setting/4`, `/5` once the team mode word follows the launch's side players), and so a room-compatibility (BuildId) input.
- **Voices in the sim** (`voiceHumanTest` patched or not, `;sim=stock`). Already in the fingerprint.
- **Rules, CPU level, team mode, seed, screen group, +0x104** (Q1). Machine-local but forced by the sidecar from
  room data, so they belong in the Request, not in BuildId. If any of the Q1 writes is ever skipped (a build
  without the fields), the build must not join rooms.
- **Display aspect.** It reaches the Setting only through +0xC0/+0xC4, which stay each machine's own: their one reader
  is the HUD's bar placement (the group 7 row above), so the display is neither forced nor a BuildId input.
- **Guests on/off and the data overlay fingerprint.** Already in the design's BuildId.

### Sidecar change (Q7)

`SfxtProduct`/`GameState::BuildId` = exe build + data fingerprint + guests + voices-in-sim + Japanese voices
(VoiceLanguage) + `kVersusSettingFormat`'s token naming the Q1 writes. About 15 lines, mostly moved from `Room.cxx`.

### Cheapest check (Q7)

Put `JPN` in copy B's language.cfg and `ENG` in copy A's. Pass: the room refuses the pair (BuildId mismatch line)
before any battle. Then the same language on both: pair accepted.

## Summary of sidecar changes

| Item | New `Build` fields (S / C) | Code | Lines |
|---|---|---|---|
| Q1 rules, seed, screen, player count | `deviceSlots` 0x447890 / 0x447770; optional `settingDefaults` 0xF8A718 / 0xF84718 | `FillRequest` group 0 / 7 / seed writes; device-list detour; count assert | ~55 |
| Q2 gems off | none | none | 0 |
| Q3 enter Versus | `sceneMgrOnMenu` 0x9F7E70 / 0x9F3710 | `MenuFlow` state machine replacing `EnterVersusNow` | ~60 (-40) |
| Q4 result -> main menu | `battleUpdateTask` 0x9ABF60 / 0x9A76B0; optional `pauseMenuVftable` 0xE25F14 / 0xE20EDC | task detour writing PauseMenu +0x44 = 2 | ~40 |
| Q5 mid-fight leave | (Q4's) | `LeaveBattle(reason)` from the abort latch | ~15 |
| Q6 pause | none | keep the Start mask; +0x48 guard | ~5 |
| Q7 BuildId | none | BuildId string | ~15 |

## Not established

1. Whether the battle reads Setting group 7 (+0xB8, +0xBC) or +0x104 at all. Forced either way. (+0xC0/+0xC4: read
   only by the HUD cockpit's bar placement, S 0x84B800; each machine's own.)
2. Whether rounds = n means best of n (wins needed (n+1)/2) or n wins. The menu labels say round count.
3. The thread `SceneMgr::OnMenu` must run on, and what caused FRaccie's black screen.
4. The "Terminal" state's own code (that it posts "End"); inferred from the ModeEvent's handler table and the
   root's handler.
5. That a Terminal transit at an arbitrary non-paused battle frame tears down cleanly.
6. Which input the battle's pause request reads.
7. No Community address was confirmed in IDA. All come from byte matching against the Steam database. Where a
   function's first bytes differ between the builds (Steam-only code such as the main menu's Store case), the
   tools report "not found" rather than guess.

## Corrections from the runs (M3 W3, 2026-12-03)

Built as `src/game/VersusLaunch` and `src/game/MenuFlow` and run on the laptop (Community v1.2 under Proton, one copy
and two copies in a private room; evidence in docs/design/EMBER_MATCH_FLOW.md). Community functions were read in the
laptop's Community IDA database (`~/sf4/re/sfxt/community/SFTK.exe.i64`, on a copy).

1. **Q3, the black screen.** The direct `OnMenu(8, -1, -1); OnMenu(3, 14, 2)` from the main menu's top window, on the
   pad update, enters Versus: main menu, one faded frame, the VS screen. No Versus window is needed or drawn; the
   two-step "safe sequence" is unnecessary. The black screen is what the mode shows when `VersusMode Launch Init` is
   answered with a row the flow map does not have: the row lookup (C 0xBD2900) never returns null, it returns a static
   empty row, and VersusMode then never creates its VS state (reproduced: a redirect row name truncated to 15
   characters, "VersusStageSele", left the game on black with `VersusEvent::Created` never called). FRaccie's own
   black screen is not reproduced as such; a wrong or missing row is the one cause seen.
2. **Q3, the thread.** The pad update (the game thread; the render thread is off) is a place OnMenu works from. The
   functor the windows call is a member binder of `SceneMgr::OnMenu` on the SceneMgr itself (C 0x443F87: object =
   MainMenuEvent +0xB0, function C 0x9F3710), so the direct call is the same call.
3. **Q3, offsets differ between the builds.** The top window's busy flag is +0x1F0 in Steam but +0x1DC in Community
   (C 0xB33880 `this + 119`); "the builds share struct layouts" does not hold for the main menu's windows. Every
   offset MenuFlow and VersusLaunch use was read again in Community code and is the same as Steam's: SceneMgr +0x4C,
   BattleEvent +0x98/+0xB0, PauseMenu +0x44/+0x48, progress +0x59C, ModeEvent +0xD0/+0xD8, options +0x40.
4. **Q1, the player count.** Create-request (C 0x9A4A80) reads the device-per-slot list as a `std::vector<int>`
   ({first, last} at the getter's result) and the options at save manager +0x08. Team mode index 1 makes two players
   a side whatever the devices; otherwise a side gets one player, two when its two slots hold different devices, and a
   CPU when it has none (device 5 when no slot has one). Forcing the list to {0, 0, 1, 1} and the team mode option to
   0 while it runs gives exactly two records, one a side (`match: players per side 1/1` in every run). "Force 1 per
   side" was right.
5. **Q1, more machine-local bytes than the table listed.** Two copies' `setting:` dumps also differed in: the side
   records' empty name (+0x00..+0x0F, an inline std::string whose unused bytes are stack bytes) and +0x2F0 (the word
   before the record's second vector); the player records' empty name (+0x00..+0x0F), +0x18 and +0x5C. The player
   record is: name std::string at +0x00, type +0x1C, device +0x20, CPU level +0x24 (-1 for a human), +0x28 = 1. All
   are forced; with them the dumps of two copies are equal outside pointer words (sfxt-setting-diff.py: 0 value
   differences, room matches 1 and 2 and the F9 pair's two matches).
6. **Q4, the result and Terminal.** On the UPDATE tick where the battle's `vf9` turns true (after the win quote
   screen), writing 2 to the pause menu's +0x44 gives `flow: VersusBattle Transit Terminal`, `flow: VersusMode Transit
   Back` and then a new main menu that takes input; the result menu is never made (grab bursts through the end). The
   battle object at BattleEvent +0x98 is `Battle::Detail::System`. Its `vf19` progress has **no vftable** (reading its
   RTTI crashed) and its team records (vector at +0x74, 0x304 each) carry the rounds won at +0x50: the winner read
   there matched the screen in every run.
7. **Q5, leaving at any frame.** Writing +0x44 = 2 during the intro and during the round (35 s in) leaves for the main
   menu the same way, twice in a row, and the next battle plays to its end with no crash line.
8. **Q6, Start.** With Start removed from the menu pad entries (held, pressed, repeat) in an Ember battle, Start
   presses (`press.txt` 4000) reach neither the pad entries nor the battle: no pause, no dialog, the timer runs on.
9. **Rounds.** One round (+0x08 = 1) and 30 s (+0x0C = 1800 frames) play as the HUD's "ROUND FINAL" and a 30 timer;
   whether 3 means best of 3 is still not run.
10. **Q7.** The game data fingerprint already carries the voice language (`;voice=jpn|other`), voices in the sim and
    the guests; a copy with `language.cfg` JPN gets another build id (`e2c44d7d...` against `04deafa7...`). The build
    id also names the Setting's forced fields (`versus-setting/1`).

Still not established: whether group 7 and +0x104 are read by the battle (forced either way); best of 3; which input
the pause request reads (the mask makes it moot); the Terminal state's own code (its effect is seen).

## The stage group and floor changes (2026-12-04)

The Setting's stage group (+0xA4, four words) is {stage descriptor, floor, 0, gate}. The game's own Versus stage select
builds it in S 0x9A8A70 (beside create-request S 0x9A9330): {descriptor from S 0x4258B0, 0, 0, 1}, then the select's floor
choice (+28 of its stage record): -1 (no floor chosen) keeps floor 0 and the gate 1; a chosen floor n writes n and clears
the gate. The battle reads the same words in the object S 0x47B8E0 returns (+0xA8 floor, +0xB0 gate). At a round's end
Flow::Main::RoundOver (S 0x835CA0) asks S 0xBB4FC0: the round-end kind (+0x4D8) is a KO (not 0, not 2 a double KO, not
10 a time over), the gate is set and floor + 1 < the stage's floor count (S 0x4FC420); then the scene request is
FloorChangeDemo instead of RoundResultDemo, and the next round is on the next floor. Only a round that does not end the
match can change floor. A replay loader (S 0xB0E7A0) copies floor and gate from a record. FRaccie's FillRequest and our
VersusLaunch until 12206e57 zero-filled the group's last word: no Ember battle ever changed floor. Now
`game::StageGroup(descriptor, launch)` writes {descriptor, starting floor, 0, floorChanges} from the room's stage choice
(All floors: floor 0 and the gate; a fixed floor: that floor, no gate).

