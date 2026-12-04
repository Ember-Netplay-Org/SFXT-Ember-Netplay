# Costume previews for SFxT Ember: feasibility study

> Superseded by `EMBER_COSTUMES.md` (as built). Corrections the runs made: request colour 1 honours the block and
> colour 2 is not needed to draw any look (file 1 with ten 1 ids is file 2 with ten 0); there is no "teal": that is
> file 2's second colours; the pictures are taken by the automatic pass only (no capture on save), full body, in each
> costume's own colours; a visit turns the editor's own pages (the manager's call leaves its windows behind).

Status 2026-12-03, branch `ember/costume-previews` (from `ember/integration` 58497334). A study and one proof of concept,
not the feature. The maintainer's choice: **option 2 with the automatic pass**. From Ember's picker the player opens the
game's own Customize screen for a fighter, edits there, and when they save Ember keeps a small picture of the game's own
frame as that look's thumbnail. Without any player effort, Ember also walks every fighter's built-in looks once in the
game's own viewer, so the picker has pictures from the first day. A live 3D render inside the picker is out of scope.

Addresses are VAs at the preferred base 0x400000: **S** the Steam exe as unpacked (`D:\sfxt-re\steam-unpacked-c`, with
FRaccie's names and ours), **C** the Community exe (Complete PC Fix v1.1/v1.2). C was ported from S with
`D:\sfxt-re\tools\port_by_signature.py` (unique masked signature, window in bytes in the table). Nothing was renamed or
saved in either database.

Other work this builds on: `ember/integration` (`D:\sf4-wt\sfxt-int`) settled what the battle request's colour selects
while this study ran (6391ed05, "a pick's colour is a colour file and a palette paint", EMBER_PICKS.md "Colours", seen
in the game on the laptop): request colour 1 is the costume's own colours, **2 is the custom colour painted from the
request's ten palette ids** (chara info +0x28), 3 to 6 are drawn all white without a block, 7 and above have no file. A
pick's colour is now 0 = colour 1, or 1-58 = colour 2 with one palette id (2-59) on every cluster. This study builds on
that and does not redo it; section 1.3 adds what the exe's own Customize and select do with the same fields (the
game's own custom colour is colour 1 with the save slot's ten ids, by the instructions; R2).

## 1. How the game's outfit system works

### 1.1 Addresses

| What | S | C | Match |
|---|---|---|---|
| Main menu `SceneMgr::OnMenu` (thiscall; kind, value, transit) | 0x9F7E70 | 0x9F3710 | EMBER_VERSUS_RE |
| Main menu transit names (10 = `CustomizeChara`) | 0x9F6190 | 0x9F1A30 | sig 16 |
| `MainMenu::MenuWndImplCustomize` vf47 (the Customize window's confirm) | 0xB307C0 | 0xB2BBF0 | sig 64 |
| `CharaCustomize::ModeEvent` vf1_o16 (registers messages and states, launches `Init`) | 0xB85C00 | 0xB80FD0 | sig 96 |
| its `CharaSelect::Finished` handler (the fighter chosen: the editor is set up) | 0xB85750 | 0xB80B20 | sig 48 |
| its `CharaCustomize::Finished` handler (writes the save, back to the select) | 0xB85B60 | 0xB80F30 | sig 24 |
| `CharaCustomize::CharaCustomizeManager` vf1 (shows costume/slot: index `costume * 3 + slot`) | 0xBC8420 | 0xBC3800 | sig 24 |
| The editor's per-frame state with the confirm (calls the commit below) | 0xBC71E0 | 0xBC25C0 | sig 64 |
| **The commit: one fighter's nine edits into the save data** (`stdcall(editor)`) | **0xB5AF10** | **0xB562F0** | sig 48 |
| `CharaCustomizeData` Get(code, costume 0-2, slot 0-2, out 40 B) | 0x7F3A80 | 0x7EE880 | sig 16 |
| `CharaCustomizeData` Set(code, costume, slot, in 40 B): marks the save dirty | 0x7F3B10 | 0x7EE910 | sig 16 |
| `CharaCustomizeData` vf1 (save: write) / vf2 (load: read) | 0x7F4AB0 / 0x7F4780 | 0x7EF8B0 / 0x7EF580 | sig 16 / 96 |
| `CharaCustomizeData` vf5 (defaults: all zero) / vf6 (valid: every value at most 63) | 0x7F39F0 / 0x7F35F0 | not ported | |
| `CharacterSelect::CharaSettingWnd` vf45 (the select's setting rows; row 5 colour) | 0x9BFAA0 | 0x9BB1E0 | sig 16 |
| `CharacterSelect::CharaSelect` vf1_o8 (a colour chosen: loads a custom slot's block) | 0x9D0EA0 | 0x9CC5E0 | twin of vf0_o8 (0x9CC720); by order |
| The select model's look (colour at +0x58, block at +0x5C) | 0x9C64D0 | not ported | |
| `versusCharaFinished` (select slot to chara info: colour and block copied as they are) | 0x9A8D00 | `Build::versusCharaFinished` | EMBER_VERSUS_RE |
| The Customize palette's builder (64 swatches; ADDRESSES.md COLOURS) | not ported | 0x620B0B | ADDRESSES.md |

### 1.2 The Customize mode: entry, scenes, save, return

- **Entry from the main menu.** Main menu, Customize, then the Customize window. Its confirm (vf47) does what the Versus
  window does, with another transit: row 0 `OnMenu(8, -1, -1); OnMenu(3, 14, 8)` (Gem Units), row 1 transit 9
  (Combos), **row 2 "Customize a character's color": `OnMenu(8, -1, -1); OnMenu(3, 14, 10)`**, row 3 transit 11
  (Profile). Transit 10 is `CustomizeChara` in the main menu's transit names. It also sets the window's busy flag
  (+0x1A0) first, as the top window does for Versus. So Ember enters it exactly as MenuFlow enters Versus
  (`kEnterCalls{{8, -1, -1}, {3, 14, 2}}`): only the transit differs. Not yet run; the PoC entered it by presses.
- **The mode** (`CharaCustomize::ModeEvent`, vf1_o16) registers the messages `CharaSelect::Created/Finished/Cancel/
  CancelRelease`, `CharaCustomize::Created/Start/Finished`, `End`, the states **`CustomizeCharaSelect`**,
  **`CustomizeCharaMenu`** and `Terminal`, and launches `Init`. It loads `ui/chara_customize/chara_customize_bg.emz`,
  the name plate and the loading icon. Every step logs a `flow:` line in sfxt.log (MenuFlow's row hook).
  - `CustomizeCharaSelect` is the game's ordinary `CharacterSelect::CharaSelect` in mode 0x1000
    (`CharaCustomizeCharaSelect` vf1_o16): the same select class, in this mode the board alone (no model, no
    setting window: section 6). Its cursor starts on Ryu on every entry in the PoC.
  - `CharaSelect::Finished` hands the editor the chosen fighter (the handler at S 0xB85750 sets the editor's fighter by
    code and opens its windows).
  - `CustomizeCharaMenu` is the editor: `CharaCustomizeManager` with `CategoryWindow` (costume and edit slot),
    `PartsTable` (the costume's colour clusters), `ColorPalette` (the 64 swatches), `CharaActorManager`/
    `CharaActorFactory` (the 3D model) and `CameraManager` (the per-fighter camera; const.lua `customize.
    camera_max_height`).
- **Per-fighter entry.** The select's cursor starts on the "last chara", which `Build::getLastChara`
  (CharaSelectSetting::GetLastChara, already in `sfxt::Build`) answers. Answering it with the picker's fighter puts the
  cursor there; the player then confirms once. Skipping the select outright (a flow redirect plus a synthesized
  `CharaSelect::Finished`) needs the message's payload mapped: not done.
- **Save.** In the editor's per-frame state (S 0xBC71E0), leaving the editor calls **the commit (S 0xB5AF10 /
  C 0xB562F0)**: for costume 0..2 and slot 0..2 it takes the editor's working colours (a map keyed `costume * 3 + slot`)
  and calls `CharaCustomizeData::Set(code, costume, slot, block)`, which writes the 40 bytes when they changed, sets
  the data's dirty flag (+0x30) and asks for a save (`SaveDataController`). `CharaCustomize::Finished` (S 0xB85B60)
  flushes the save data. In the PoC, Back (pad 0x80) out of the editor after an edit saved it (section 6); by the
  instructions, Start (0x4000) with unsaved edits opens `ID_DLG_GAM_1700` instead (not run).
- **Return.** `End` ends the mode; `ProdGameRoot` takes the finished mode with Transit `Back`: the main menu again, as
  after a Versus battle. MenuFlow already sees that (`MainMenuLoading`, then `MainMenu`).

### 1.3 The data model

- **Costumes.** const.lua `costume_num`: 3 for the 50 regular fighters, 1 for the five guests (155 costumes in all).
  A costume entry holds only `foot` (the footstep sound: `shoes`, `bare`, `giant`, `super_giant`): no gameplay value.
  On disk each costume is `<CODE>_<NN>.obj.emb` (textures, about 7 MB), `.obj.emo` (model, 0.7-1.3 MB),
  `.color_cluster.lua`, `.2ry`/`.4ce` (cloth), `.pdr.emm`, and **six colour materials `<CODE>_<NN>_<MM>.obj.emm`**
  (MM 01-06; the 50 regular fighters have all 18, the guests 6). Move data (`.bac`, `.bcm`, `.bvs`) is per fighter,
  not per costume. The editor offered only two costumes, "Original" and "Swap", for Ryu, Ken and Chun-Li in the PoC's
  save (R12; DLC flags `DLC::CharaCostumeAuthorizedFlags` not read).
- **Colour clusters.** `<CODE>_<NN>.color_cluster.lua` lists up to ten clusters of the costume (Ryu costume 1: SKIN,
  HAIR, CLOTH1, CLOTH2, PARTS1-PARTS4: headband, gloves, belt, belt logo), each a group of mesh parts.
- **The palette.** 64 swatches, RGBA floats, built at boot (C 0x620B0B); 16 of them are blank in the PC exe and
  `ConsoleColours.cxx` fills them (FRaccie's console colours). The DLC colour table's ids (4-59, palette index = id - 2)
  are **palette entries for custom colours, not pick colours**: a DLC colour pack added swatches to Customize.
- **Custom colours: the customisation record.** `CharaCustomizeData` keeps a map from the fighter's three-letter code
  to **3 costumes x 3 edit slots x 10 clusters, one int32 palette index (0-63) each: 40 bytes per edit, 360 bytes per
  fighter**. Defaults are all zero (vf5); vf6 refuses a value above 63. In the save stream (vf1) each fighter is its
  code (4 bytes) then the 360 bytes, so 364 bytes a fighter and about 20 KB for 55; it is part of the save file
  (`documents\CAPCOM\SFTK\savedata\...`, SaveDataControllerImplWin32).
- **What the select offers** (CharaSettingWnd vf45, row 5, and the select's restore, S 0x9C65B0): five colour
  choices. Choices 0 and 1 hand the select's listener colour 1 and 2 with no slot; **choices 2-4 are the custom slots
  0-2**, handed over as (colour 1, slot), and the listener (`CharaSelect` vf1_o8) then loads that slot's 40 bytes from
  the save with Get(code, costume, slot). The select slot carries them at +0x24..+0x4B and `versusCharaFinished`
  copies them to chara info **+0x28..+0x4F** of the battle request (EMBER_VERSUS_RE Q2). The block with no custom slot
  is zero (S 0xE0DB40, 40 zero bytes).
  - **The game's own custom colour is request colour 1 with the slot's block**, not colour 2. Checked in the
    instructions (not run): CharaSettingWnd vf45 loads `ebx = 1` for choices 2-4 (S 0x9BFB3B, `mov ebx, 1`); the
    listener stores that colour and the 40 bytes into the select's model (S 0x9C64D0: +0x58 colour, +0x5C..+0x83
    block); `versusCharaFinished` (S 0x9A8D00) copies the slot's colour and block into chara info +0x08 and +0x28
    unchanged. With `ember/integration`'s runs this reads as: under colour 1 the block's ids paint the clusters, **id 0
    being "Normal 1" (the costume's own colour of that cluster) and id 1 "Normal 2"** (the editor's palette starts with
    exactly those two entries, section 6), so an all-zero block is the costume's own colours, which is what those runs
    saw for colour 1. Colour 2 is file 2's material, where id 0 has no "own colour" to fall back to (teal). Colour files
    3-6 are not offered by the game's select at all (its colour row has five choices: colour 1, colour 2, Custom 1-3).
    One forced Versus with colour 1 and a non-zero block settles it (R2); if it holds, a pick's custom colour is
    "colour 1 + ten ids", and a one-swatch paint can be colour 1 with that id on every cluster too.
- **How a battle gets it.** By value, in the request: the select copies the local save's block into the request. A
  battle never looks a slot up by id. So the opponent's custom colours can only appear if the ten ids travel with the
  pick (section 2.4).

### 1.4 The model viewers and what a look costs to show

| Viewer | Shows | Driven by |
|---|---|---|
| Customize editor (`CustomizeCharaMenu`) | one fighter, full height on the right half, brick-wall background, idle animation, per-fighter camera; any offered costume and edit slot | the editor's own windows; direct calls not mapped (CharaCustomizeManager vf1 takes the slot) |
| Character select (Versus) | the cursor fighter(s) with the setting window's costume and colour (in Customize mode: no model) | CharaSettingWnd rows; the listener vf1_o8 (side, colour, slot) |
| VS screen (`VersusVersus`) | all four fighters of a request, posed | **already driven with no presses** by VersusLaunch (any costume, colour, block) |

There is no gallery or model viewer elsewhere in the exe (no such strings or classes). A new costume costs the
`.obj.emb` (about 7 MB of textures), `.obj.emo` and the material; a new colour of the same costume only its `.emm`
(13-50 KB). Section 6 has the measured times.

## 2. Option 2 design

### 2.1 The journey

1. On the team page, the costume or colour row's value panel (`OfferSteps`) shows a card per look (section 2.5). The
   colour panel ends with **Custom 1, Custom 2, Custom 3** (the game's own three edit slots of that costume) and
   **Edit colours in the game**.
2. Edit: the shell hides as it does for a match; Ember answers `getLastChara` with the fighter and calls
   `OnMenu(8, -1, -1); OnMenu(3, 14, 10)` from the main menu (MenuFlow, a second entry beside Versus: `MenuEntry
   {Versus, CustomizeChara}` with its transit; the same refusals). Allowed out of a room, and in a room while not Ready;
   a match granted meanwhile is `Deferred` as now (RoomBattle) until the main menu is back.
3. In Customize the game has the input: MenuFlow's new screen `Customizing` makes `HoldsMenuPads` false, the keyboard
   and mouse go to the game, and Start does not open the shell. F10 stays Ember's and means "leave Customize" (it posts
   the game's own Back, never a forced Terminal mid-save).
4. The cursor is on the fighter; the player confirms, edits, and leaves the editor. **In the PoC, leaving the editor
   with Back after an edit saved it** (the save icon turns on the select screen; `CustomizeCharaMenu Transit
   CharaSelect`): there is no separate save button on that path. Start with unsaved edits opens `ID_DLG_GAM_1700`
   (IDA; not run).
5. **Ember knows the save happened** by a detour of the commit (S 0xB5AF10 / C 0xB562F0): before calling the
   original it notes the fighter's code (the editor's +8 string) and reads the nine blocks with Get; after it, reads
   them again. The slots whose bytes changed are the saved edits. The look on screen is the editor's current index
   (`costume * 3 + slot`, CharaCustomizeManager). One detour, no polling.
6. Leaving without an edit: the commit runs with nine unchanged blocks, nothing changes. Leaving the mode (Back from the
   select: `CustomizeChara Transit Back`) brings the main menu; MenuFlow sees it take input and the shell reopens on
   the team page where the player left it, the edited slot chosen if one was saved.

### 2.2 What is captured

- **Which frame.** Not the one after the save: the commit runs as the player leaves the editor, and the next frame is
  the select screen (section 6). So while the editor is open, each presented frame's model box is copied **on the GPU**
  (`StretchRect` from the back buffer into a 192 x 240 render target, linear filter: the shrink for free, no stall)
  into a small ring; the commit's detour reads back the ring's best frame (one `GetRenderTargetData` of 180 KB).
  "Best": the editor pulses the selected cluster (it brightens and fades over about a second, section 6), so the frame
  with the lowest mean brightness in the last second is the one without the pulse. Cost while the editor is open: one
  small GPU copy a frame.
- **Which rectangle.** The editor's model box (`ViewerBox`, `PlaceBox`) in units of the frame's **16:9 stage**: the
  editor lays everything out on the largest centred 16:9 rectangle (bands above and below at 5:4, section 6). One
  constant per viewer: `kDefaultBox{0.50, 0.22, 0.608, 0.76}`, measured. The bottom-left corner of that box holds a few
  letters of the editor's "Default Palette" hint; a narrower box loses the wide costumes' capes and claws, so the
  feature either hides the hint layer while it captures or accepts it (R13).
- **How.** The existing D3D9 hook's frame callback (`gameFrame`, before Ember draws): `GetBackBuffer`, a resolve when
  multisampled, `GetRenderTargetData` into a system-memory surface, `LockRect` (`src/preview/PreviewCapture.cxx`).
- **Stored.** A PNG, **192 x 240** (4:5, the box shrunk by area average), RGB. The PoC's unfiltered PNGs are about
  100 KB (the brick background is noisy); with PNG row filters about 60 KB, as JPEG about 15-20 KB.

### 2.3 Storage

Beside Ember's settings, `SFxTEmber\looks\` (the product's settings folder):

- `looks.json`: the game data fingerprint (`sfxt/GameData` plus `roster::Fingerprint()`), the box version, and one entry
  per picture: fighter code, costume, kind (`builtin` with the colour number, or `custom` with the slot), the
  SHA-256 of the 40-byte block for a custom one, the file and the time.
- `<CODE>\c<costume>-<colour>.png` for built-in looks, `<CODE>\c<costume>-s<slot>-<hash8>.png` for edits.
- **Stale detection.** The picker reads the slot's current block from the game's own data (Get, a call on the game
  thread) when it shows the row; a hash that differs from the entry's means the picture is stale (an edit made by
  another tool, or a save restored). A stale or missing custom picture falls back to a **swatch strip** drawn from the
  block and the palette (ten chips of the swatches the clusters use), which needs no capture at all.
- A fingerprint change (game data, a new patch) drops the built-in pictures (the pass runs again); custom pictures are
  kept and checked by their hash.

### 2.4 Netplay: what must travel

- **The block.** For a custom colour the battle needs the ten palette ids in both machines' requests (chara info
  +0x28, with request colour 1 as the game's own select sends it, R2). One byte each: **10 bytes per fighter, 20
  per team** (`ember/integration`'s count; the save's own values are at most 63, so 6 bits would do, but the bytes
  keep the codec trivial). Today's pick carries one id for all ten clusters inside the colour number (`PaintOf`),
  which needs nothing new. A real custom colour does: the library's wire pick (`wire::ConfirmedCharaConditions`,
  9 bytes, one spare) cannot carry ten more. Two places could:
  1. **The room's pick** (recommended): an opaque per-seat appearance payload of at most 32 bytes in the room model's
     JSON pick, which the room server and the bridge carry without reading, given to `GameCatalog` to validate
     (SFxT's codec: 20 bytes, every id 0 to 63, the save's own check, `CharaCustomizeData` vf6). The VS screen and
     the table then show it too. A library request (L6 below).
  2. The match link's side channel before the battle loads (RoomBattle exchanges the two payloads after
     `Battle::Enter`). No library change, but the room table never sees the colours.
- **Both requests must be identical.** The rollback core compares state hashes between peers; whether chara info
  +0x28 (or what the battle copies from it) is inside a hashed range is not established. Sending the block always
  removes the question: never "owner sees custom, opponent sees colour 1". So there is no owner-only mode.
- **Does gameplay read costume or colour?** The evidence says no: const.lua's costume entries hold only the footstep
  sound class, every per-costume file is a model, material, texture, cloth or shadow file, move data is per fighter,
  and the block is ten palette indices validated against the 64-entry palette. That is not a proof that no simulation
  code reads chara info +0x04/+0x08/+0x28. The proof is cheap (R3): a synctest pair where the two requests differ only
  in colour and block, comparing the core's gameplay hash every frame. With identical requests it does not matter.
- **Thumbnails stay with their owner.** Pictures are not sent: size (60-100 KB each), and a picture is content a
  stranger would see (moderation). The opponent's client draws their custom look as the swatch strip from the 20
  bytes it receives; built-in looks it draws from its own pass.

### 2.5 How the picker shows them (EMBER_PICKER.md 2.3, 2.4)

- **Team page value panel** for Point/Partner costume: cards of 4:5 pictures (the costume in its own colours, colour
  1) instead of numbers; at 1280x720 four across in the left column (cards 120 x 150 plus a 24·s caption), the chosen
  card with the accent foot. The colour panel: "Own colours" (the costume's picture), the palette colours as chips (a
  pick's colour 1-58 paints every cluster one swatch, which a chip shows as well as a picture would), then Custom 1-3
  of that costume (the saved picture, or the swatch strip on the card ground), then "Edit colours in the game".
- **Team pane** (board pane and team page): the slot's portrait (160·s square) gives way to the look picture at
  128 x 160·s when one exists; the face stays the board's.
- **Room table** seat caption unchanged; L1 (two faces per seat) could later use the look picture.
- Memory: a picture is 192 x 240 x 4 = 184 KB as a texture; the 155 costume pictures would be 28 MB, too much to warm
  with the faces. The picker loads only the pictures of the two fighters on the team page (at most 2 x (3 + 3)),
  decoded on the art worker, inside `SfxtPictures`' budget.

## 3. The automatic pass

**Method: the Customize editor.** The pass needs a viewer that shows one look at a time at a steady pose and camera.
Three were considered (section 1.4):

1. **VS screen through VersusLaunch.** Works today with no presses, four looks a launch; but the fighters are posed in
   pairs at an angle, partly overlapped, and a launch goes on into the battle's load before Ember can leave
   (`RequestLeaveBattle` is `Pending` until the first UPDATE tick). Not used.
2. **The Customize editor** (recommended, and what the PoC walked): one model on the right of a fixed layout, idle
   animation, per-fighter camera, the same picture option 2 saves, so built-in and custom pictures match. Its palette
   starts with **"Normal 1" and "Normal 2"** (the costume's colour files 1 and 2) before the swatches, so it can show the
   built-in colours as well as the edit slots (R4 answered in part).
3. **The character select** in Customize mode: in this mode it shows no model (section 6). Not usable.

**Driving it.** For a first pass, in-process presses work (the PoC: `SFXT_PRESS` masks; costume 0x100/0x200, edit slot
0x400/0x800, fighter by the select's directions, Back 0x80). They are timing-sensitive and can be disturbed. Direct
calls are the target (P3): the editor's fighter from a synthesized `CharaSelect::Finished` (or the cursor seeded by
`getLastChara` and one confirm), the costume and slot through CharaCustomizeManager vf1 (S 0xBC8420).

**What it captures.** With the pick model of `ember/integration` there is one built-in look per costume: colour 1, the
costume's own colours. A pick's colours 1-58 paint every cluster with one palette swatch; a chip of that swatch next
to the costume's picture says as much as a picture of a one-colour fighter would, so they are not captured. **155
pictures** (50 x 3 + 5 x 1), fewer if the editor offers fewer costumes (R12). Custom slots get their pictures from
option 2 only.

**Time.** Measured by presses (section 6): a fighter's model is on screen 0.3 s after the select's confirm and settled
(its white fade-in done) by about 1.5 s; a costume change shows the new model within 0.2 s and is settled by 1.5-3 s
(some costumes move the camera); back to the select about 1 s. So about **8-9 s a fighter with three costumes,
7-8 minutes for the roster** by presses, about 5 minutes with direct calls (the game's fades are the floor).

**When it runs.** Recommended: **in the background while Ember's shell covers the screen and no match is due**, the
fighters of the stored team and the remembered looks first, then the rest. The shell is a full-screen cover, so the
game behind it may be in Customize; a room can be hosted or joined meanwhile (the room lives in the runtime). When the
room grants a match, the pass leaves the editor and the mode (two Backs, about 2 s) and RoomBattle's `Deferred`
waits for the main menu, as it does now. Not on first start with a blocking progress line (7-8 minutes); a fighter
without pictures shows numbers and chips, as today.

**Size.** 155 pictures at 192 x 240: about 15 MB as the PoC writes them, 9 MB with PNG row filters, 3 MB as JPEG.

**Invalidation.** The pass result is keyed by the game data fingerprint and the box version; a change re-runs it.
Custom pictures are keyed by their block's hash (2.3).

## 4. Risks and unknowns, each with its cheapest experiment

| # | Risk or unknown | State after the PoC | Cheapest experiment |
|---|---|---|---|
| R1 | The direct entry `OnMenu(3, 14, 10)` from the main menu shows a black screen or skips state the window sets up | The transit is confirmed (`MainMenu Transit CustomizeChara` from the window's own confirm); the direct call is not run | MenuFlow's entry with transit 10 once: the `flow:` lines and one capture |
| R2 | Request colour 1 with a non-zero block paints the clusters (the game's own custom colours, 1.3) | Read in the instructions, not run | One developer Versus with colour 1 and the block all 4 (red): `LaunchFighter` with colour 0 and a paint (`ember/integration`) |
| R3 | The simulation reads costume or colour (a desync when they differ) | Open; moot if the block always travels | Synctest pair whose requests differ only in colour and block; compare the core's gameplay hash per frame |
| R4 | The editor shows only edit slots, not built-in colours | Partly answered: "Normal 1" and "Normal 2" are palette entries | Pick "Normal 2" for every cluster and compare with a Versus in colour 2 |
| R5 | The frame after the save shows no model | **Confirmed: the save happens as the editor is left; the next frame is the select** | Designed around: the GPU ring of model boxes (2.2) |
| R6 | The back buffer is not readable (DXVK, multisampling, another overlay) | **Readable on Proton/DXVK** (MSAA off); Windows not run | One run of the same build on the Windows desktop when it is free; one with MSAA on |
| R7 | The model's box moves with the resolution or aspect | **Same box at 1280x720, 1600x900 and 1280x1024** (on the 16:9 stage); wider than 16:9 not seen | One 2560x1080 run |
| R8 | Pass time too long | Measured: 7-8 minutes by presses | P3's direct calls, timed |
| R9 | Releasing the game's input for Customize leaks a press into the shell or the room | Open | `HoldsMenuPads` with a `Customizing` screen; Start and F10 pressed in the editor |
| R10 | The save changes outside Ember (another tool, a restored save) | Covered by the block hash (2.3) | A test of the index with a changed block |
| R11 | The library will not carry a per-seat payload (L6) | Open | Ask the library's owner; fallback: the match link's side channel (2.4) |
| R12 | Which costumes the editor offers | Ryu, Ken and Chun-Li showed **Original and Swap only** (two of `costume_num`'s three) in this save; which costume number "Swap" is, and whether the third needs a DLC flag, is not read | Log the editor's costume index on each change (CharaCustomizeManager +0x24 index / 3) and compare with const.lua |
| R13 | The editor's "Default Palette" hint sits in the box's bottom-left corner | Seen at every resolution | Find the hint's GFx layer and hide it during the capture, or accept it |
| R14 | The selected cluster pulses (brightens and fades about once a second) | **Seen** (section 6) | Designed around: the darkest frame of the ring; the pass can select the smallest cluster instead |
| R15 | First-visit help windows (`initial_window_color_customize`, four pages, then a notice) | Seen once per save; Back and Confirm close them | The pass closes them as the PoC did, or sets their "seen" flag in the save |

## 5. Work plan

| Package | What | Lines (with tests) | RE |
|---|---|---|---|
| P1 | MenuFlow: a second entry (`CustomizeChara`, transit 10), the `Customizing` screen, input released, the return to the team page; `getLastChara` answered | 150-200 | 0.5 day (R1) |
| P2 | The save hook: the commit's detour (Get before and after), which slots changed, the editor's current index; the GPU ring of model boxes and its readback; `looks.json` and the files (`LookStore`) | 350-450 | 0.5 day (R12) |
| P3 | Editor driver for the pass: fighter, costume, colour or slot by direct calls; the pass scheduler (background under the shell, yields to a match); the help windows | 350-500 | 2-3 days (R4, R8, R15) |
| P4 | Picker: look cards in the value panel, the pane's look picture, the colour chips and the swatch strip from block and palette (reads the palette the game built) | 300-400 | 0.5 day (the palette arrays on Steam) |
| P5 | Netplay: the 20-byte appearance payload in the pick (codec, validation, `BattleLaunchFromRoom` fills chara info +0x28 with colour 1, R2), the library's L6 | 150-250 here, plus the library's change | none (R2, R3 with `ember/integration`) |
| P6 | Thermo-nuclear review, laptop runs (Proton) and one Windows run, docs | | |

Total about **1,300-1,800 lines and 4-5 days of RE and runs**, plus the library's L6. The PoC's capture
(`src/preview`, about 330 lines with its test) becomes P2's capture with the command file removed; its command
grammar lives in the pure half only so that it is testable, and goes with the command file.

**A first version** (recommended): P1, P2, P4 and P5 without the pass. The player's own edits get real pictures, every
custom look has its swatch strip, built-in looks keep numbers with colour chips, and the opponent sees the custom
colours in the battle. Then P3 (the pass) as the second step, once R4, R12 and R15 are known. Cut first if needed: the
picture of a custom look (the swatch strip alone tells the slots apart), the room table's use of pictures.

## 5.1 Requests

- **L6, to the library's owner:** an opaque per-seat appearance payload (at most 32 bytes) in the room's pick, carried by
  the room server and the bridge without reading it, validated by the game's catalog. SFxT uses 20 bytes (two
  fighters' ten palette ids).

## 6. The proof of concept

`SFXT_PREVIEW_CAPTURE=1` (docs/guides/DEV_SWITCHES.md), `src/preview/` (`PreviewImage`: box, crop, shrink, PNG, the
command, with `tests/preview/preview_image_test.cxx`; `PreviewCapture`: the device readback and the files), one seam in
the host (`sfxte::SidecarLayer::gameFrame`, called with each presented frame before Ember draws). Not wired into the
picker.

**Run** (2026-12-03, laptop, Proton Experimental with DXVK, Community v1.2, one copy, rig
`~/sf4/scratch/sfxt/costumes`, clang cross build of this branch; MSAA off, motion blur on). The main menu, then
Customize, Character Color, the help pages and notice, the select, then the editor for Ryu, Ken and Chun-Li, each in two
costumes, by `SFXT_PRESS` presses; `capture.txt` commands from the harness. Pictures in
`notes\sfxt\costume-previews\` (outside the repository).

| What | Result |
|---|---|
| Reading the frame under Proton/DXVK | Works: `GetBackBuffer` + `GetRenderTargetData` + `LockRect`, X8R8G8B8, no multisampling |
| Read time | 9-19 ms at 1600x900, 10-31 ms at 1280x1024 (83 ms once while another engineer's build ran) |
| Crop, shrink, two PNGs, write (on the game thread) | 134-237 ms with the 2.5 MB whole-frame PNG; a thumbnail alone is about 15-20 ms (the bursts' spacing) |
| Entering Customize | `MainMenu Transit CustomizeChara`, the mode's `Init` within 0.3 s, the help window 1.2 s after the confirm (first visit only) |
| The select (customize mode) | Shows no model: the board only |
| Select confirm to model on screen | 0.3 s (Ken); white fade-in settled by about 1.5 s |
| Costume change to model on screen | under 0.2 s (a loading icon for 2-3 frames), settled by 1.5 s; Ken's swap costume moved the camera and needed 3 s |
| The selected cluster | pulses: brighter over about 0.7 s, back over about 0.3 s (16-shot burst, `blink`) |
| The save | leaving the editor with Back after an edit saved it (the select screen with the save icon is the next frame) |
| Resolutions | 1600x900, 1280x720: the same layout scaled; 1280x1024: the same 16:9 layout 1280 wide, bands above and below. The box placed on the 16:9 stage gives the same picture at all three (`CNL-720-box`, `CNL-54-stagebox`) |
| Thumbnails | 192 x 240 RGB PNG, 98-103 KB each (no row filter) |
| Three fighters x two costumes, automatically | `auto-six.sh`: game start, menus, help pages and six captures by presses alone, **54 s from the game's start** (about 25 s of it the boot); the same six at 1600x900 and at 1280x1024 framed alike. Two of the six caught Ryu's pulsing skin cluster (R14) |
| The editor opens on an edit slot | It shows "Custom 1" of the costume; after this run's test edit, Chun-Li's Custom 1 has a blue skin, and the automatic run shows it. A pass for "own colours" must show a slot whose ten ids are 0 ("Normal 1" everywhere), a scratch slot it never saves |
| Quirks | No Proton-specific one. Another rig's input reached this copy once (since fixed in `sfxt-pair.sh`), which is how the first "Ryu Original" became a second Swap: retaken |

Files: `ryu-original.png`, `ryu-swap.png`, `ken-original.png`, `ken-swap.png`, `chunli-original.png`,
`chunli-swap.png` (the six thumbnails of the stepped run), `six-looks-manual.png`, `six-looks-auto-1600x900.png`,
`six-looks-auto-1280x1024.png` (each six side by side), `editor-1600x900.png`, `editor-1280x720.png`,
`editor-1280x1024.png` (whole frames), `cluster-pulse.png`, `costume-change.png`, `editor-load.png` (bursts),
`resolutions.png` (the 720p and 5:4 crops side by side). The rig's scripts (`costumes.sh`, `auto-six.sh`) stay in
`~/sf4/scratch/sfxt/costumes` on the laptop; the game copy, prefix and build tree were removed.

## 7. Open product questions for the maintainer (with the recommended default)

1. **Custom colours in a room's match** need the library's per-seat payload (L6). Default: yes, ask for L6; the
   opponent always sees the real custom colours in the battle (there is no owner-only mode: both requests must match).
2. **The opponent's view of a custom look outside the battle** (room table, picker of the other seat). Default: a
   swatch strip from the ten ids; pictures never leave the owner's PC.
3. **"Edit colours in the game" inside a room.** Default: allowed while not Ready; a granted match waits for the main
   menu.
4. **The automatic pass.** Default: second step, in the background under the shell, yielding to a match; no blocking
   first-start pass.
5. **The editor's hint text** in the picture's corner (R13). Default: hide it if the GFx layer is cheap to find,
   otherwise accept it.
6. **Paint colours 1-58** (one swatch on every cluster). Default: a chip beside the costume's picture, not a picture
   each (8,990 pictures otherwise).
7. **First version without the pass** (P1, P2, P4, P5). Default: yes.
