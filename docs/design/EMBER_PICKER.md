# Ember's picker for SFxT

A player of SFxT Ember never sees the game's character select. They build their team in Ember's picker, which must
read as the same product as SF4 Ember's and SFV Ember's pickers: the same frame, the same navigation, the same place in
the room, the fighters' faces, costume and colour, a stage with its picture, and Random. SFxT differs in one way: a
pick is a **team** of two fighters, the point and the partner, each with a costume, a colour and a gem set (`EMBER_GEMS.md`). The team travels in Ember's one-fighter pick through `src/ember/SfxtPick.*` (`docs/design/EMBER_PICKS.md`).

1. How SF4's and SFV's pickers behave and look, and where they differ.
2. The SFxT picker: flow, layout at 1280x720, input, the team on a room table, empty states.
3. Reuse: what is used from the library as it is, what is game-specific, what would move into the library.
4. Art: which of the game's own files show each fighter and stage (implemented: `src/ember/SfxtArtFiles`,
   `SfxtArchive`, `SfxtPortraits`, `SfxtSelectLayout`), with the evidence and the coverage.
5. Library requests, and what the UI step needs from the shell branch.

Sizes are logical pixels times the UI scale `s`, which the overlay hands `ApplyTheme` with the player's interface scale
(1.25 more in TV mode; at least 0.6). SF4 Ember uses `max(window DPI scale, back buffer height / 1080)`
(`sf4e__Overlay.cxx` `OverlayScale`); SFV Ember passes height / 1080 likewise (`Overlay.cxx`). SFxT's overlay takes
SF4's rule (both are Direct3D 9 games in a window): at 1280x720 on a 100 % display `s` is 1, so the wireframes below
are true pixels.

## 1. SF4 Ember and SFV Ember

### 1.1 What both share

Both pickers are pages of the library's `GameMenu` (`ui/GameMenu.hxx`), shown inside the shell's own page, so the
frame, focus, sounds and inputs are the same everywhere in Ember:

- **Frame.** A header with Back and the title, the body, a status line, and the hint bar at the foot with the button
  prompts on the left and the status on the right. A two-column page has the list on the left and a detail pane on the
  right (`v2::SideBySide`).
- **Navigation** (`MenuNavigation.hxx`, `GameMenu.cxx`, `ControllerNavigation.hxx`):

  | Action | Pad | Keyboard | Mouse |
  |---|---|---|---|
  | Move | D-pad, left stick | Arrows | Pointer over an entry focuses it |
  | Select | A | Enter, Numpad Enter, Space (no text field active) | Left click |
  | Back | B | Esc, Backspace (no text field active) | Right click |
  | Step a value row | Left/Right | Left/Right | Click its value |
  | Room shortcuts | X Fighter, Y Options/Table, View Chat | F, T, C | - |
  | Describe (screen reader) | - | F2 | - |

  Holding a direction steps once, again after 0.35 s, then every 0.085 s; Up/Down win over Left/Right. On a board the
  pad moves to the nearest card as drawn (`PressEntry` places each entry).
- **Stored as it goes.** Neither has a staged pick or a cancel: each Select or step stores the pick at once. The room's
  Ready sends it (`ShellGame::AddPick`); the last look of each fighter is remembered.
- **Openings.** The room opens the picker on a page (`SelectionStart`: Board, Roster, LookUltra, Costumes, Ultras,
  Stage, Options). Opened for one change, the change closes it and Back from that page returns to the room.
- **Stage is P1's.** Out of a room anyone chooses; in a room only P1 does, P2 sees the cards and "only P1 chooses".
- **Random** is a card on the board; chosen, the runtime rolls a fighter for each game (`room::RandomFighterPick`) and
  the pick is the rolled fighter in the look last used on them (`RolledPick`).
- **Theme.** Colours come only from the product's `ShellTheme` through `v2::Colors()` and `v2::PanelGround()` (ink,
  frame, panel, button, header for the focused fill, hover, border, accent, accentLight, text, muted, danger); body text
  in Inter, titles in `HeadingFont()`; caption text capped at 15·s.

### 1.2 SF4 Ember (`ui/FighterSelector.cxx`, `ui/AppearanceGallery.cxx`, library, SF4's side)

- **Board** (home): eight cards across the whole body, nothing beside it, in the game's own select order
  (`RosterDisplayOrder`), each square card the portrait fitted in it over an ink strip with the name (15·s at most);
  the saved card ruled in the accent, the focused one framed; a fighter the player does not own keeps its place, dimmed
  (ink at 65 %). Random is the last card: a large "?" in the text colour (accent when saved).
- **Select on a fighter** stores it and opens their page, "look": Costume, Color and Ultra rows (Left/Right step,
  Select opens a picture grid), Edition, Stage, Additional options (personal action, win quote, handicap) and
  "Ready with Ryu", which closes. The detail pane shows the stored pick in words and its picture (the costume cutout,
  at most 300x250).
- **Costume and colour grids:** a card per costume in the colour worn; Select on a costume shows all its colours; Select
  on a colour stores costume and colour together. Back leaves without storing.
- **Stage page:** Random first, then the game's stages and installed custom ones, cards as many across as fit 220·s,
  each its picture over its name, the stored one badged "Saved"; a Random pool page switches stages in and out.
- **Art:** the game's `sel_<CODE>.tex.emz` portraits read at run time (cropped to content; 128 thumbnail, 512 large),
  Ember's packaged costume cutouts, the game's own Ultra marks and random tile (`Sf4SelectionArt.cxx`).
- **Table:** a seat shows the fighter's portrait or whole figure (Settings, Room layout, Pictures) and the caption
  "name · costume · Ultra" (`RoomPanelTables.cxx` `SeatCaption`).

### 1.3 SFV Ember (`src/ember/SfvSelectionScreen.cxx` and `SfvPick*.cxx`, SFV's repository, about 4,000 lines)

- **Board:** the game's own select grid (`data/select-grid.json`, 24 columns, two rows, the second staggered half a
  tile left), measured at 1080 lines: tile pitch 70 by 151, slanted frames 64x142, the game's 116x144 select icon in
  each, mirrored on the right half; Random a tall plate between the halves, ELEVEN a card of its own. No captions. The
  board scales to fit and centres on Random.
- **Pane:** to the right of the board when the body is at least 820·s wide: `min(380·s, 0.4·body)` (380 is the game's
  banner width), 24·s from the board, on the panel ground. It shows the focused card: banner, name, costume, colour,
  the loadout.
- **Select on a fighter** stores it and opens "look" on Costume: Fighter, Costume, Color, Costume code, V-Skill,
  V-Trigger, [Size in a Tiny room], Stage, Done. Costume cards (the costume in its first colour) lead to colour cards
  (the colour's cutout, or the game's two-tone swatch while it loads or where there is none); a colour stores both.
  Loadout cards: V-Skills on one line, V-Triggers on the next, picture over name and note.
- **Stage cards:** the game's 674x238 stage icon (or its 2048x512 background, centre-cropped), Random first; a stage the
  opponent lacks or the room bans is dimmed with its reason.
- **Art:** the game's own textures by object path at run time (`StaticLoadObject`, two a frame, only at the menu),
  the face square found from the icon's alpha (`SfvFaceCrop`), packaged cutouts and loadout pictures.
- **Table:** `roomFacesArePicks`: a seat shows the picked fighter (else "?"), caption "name · costume · loadout".

### 1.4 Where they differ

| | SF4 Ember | SFV Ember |
|---|---|---|
| Board | 8 across, square cards, name strip, full width | the game's grid shape, slanted tiles, no caption, pane beside |
| Random | last card | its own plate in the middle |
| After a fighter | "look", focus where it was | "look", focus on Costume |
| Look rows | Costume, Color, Ultra, Edition, Stage, Options, Ready | Fighter, Costume, Color, Costume code, V-Skill, V-Trigger, Stage, Done |
| Costume and colour | picture grids (packaged cutouts) | cards (cutouts, swatch chips) |
| Stage cards | 220·s across, packaged pictures, Random pool page | 120-340·s wide, the game's icons, bans |
| Closing row | "Ready with Ryu" | "Done" |
| Art source | game portraits + Ember's packaged cutouts | the game's textures + packaged cutouts |

What a player recognises in both: the board of faces in the game's own order, Select opening the fighter's page of
value rows beside a picture, a picture grid for each choice that has pictures, the stage as picture cards with Random
first, P1 choosing the stage, and nothing to confirm.

## 2. The SFxT picker

### 2.1 Principles

- The same `GameMenu` frame, entries, navigation, value rows, value panels, status line and hints as both games:
  nothing new to learn and nothing new to draw.
- The board is the game's own select screen's arrangement (as SFV's), read from the player's game
  (`selector_layout.emz`, section 4.3): Street Fighter on the left, Tekken on the right, Random where the game has it.
- The second fighter lives where SFV's pane already is: the pane beside the board becomes the **team pane**, two slots
  stacked, Point over Partner. The board fills the slot that is marked; nothing else about the board changes.
- A team never has one fighter twice, and the board says so itself: the other slot's fighter is a **taken tile**.
- Stored as it goes, like both games; Done closes.

### 2.2 Flow

```
room  --Fighter (X / F) or "Change fighter"-->  BOARD, Point marked
BOARD  Select a fighter  --> Point stored, Partner marked (board stays)
BOARD  Select a fighter  --> Partner stored --> TEAM page (focus: Point costume)
                                                  opened for the roster: closes to the room instead
TEAM   Point / Partner rows  --> BOARD with that slot marked
TEAM   Stage row (P1)        --> STAGE page --> Select a stage: stored, back to TEAM
TEAM   Done                  --> room
Back: STAGE -> TEAM -> BOARD -> room
```

- On the board, Right off the end of any row reaches the pane at the head of the slot the board fills (never a row
  level with the tile: Left and Right on a value row step it, so the way back would change a costume); Select on a
  slot's head marks it and returns focus to that slot's fighter on the board. Under each head the pane has that
  fighter's Costume, Colours and Gems rows, the team page's own (Left and Right step them; Select on Gems opens the
  Gems page), then the Stage row (Select: the stage page, which comes back to the board) and "Team and stage", which
  opens the team page. A whole team is made without leaving the board (Beta 23; the beta group's mockup, Discord
  2026-12-11); the team page keeps what the pane has no room for: Customize colours and the stage's floor.
- **Taken tile.** With Point marked, the Partner's tile carries a PARTNER badge (and the reverse). Select on it swaps
  the two fighters, each with their own costume and colour; the status line says "Select swaps Point and Partner"
  while it is focused. The marked slot's own fighter carries its badge and Select on it keeps it and moves on. There is
  no error and no refused Select: every tile does something sensible.
- **Remembered looks.** Choosing a fighter brings back the costume and colour last used on them (as both games do).

### 2.3 Board at 1280x720

```
 x: 24        161                                   715       876                     1256
   +---------------------------------------------------------------------------------------+ 0
   | [< Back]  (mark)  FIGHTERS                                                            |
   |---------------------------------------------------------------------------------------| 76
   |                                                           |  TEAM                     | 90
   |          ..  ..  WHC GKI PCM LRS ALS ..                   | +-----------------------+ | 120
   |          ..  ?   GUL ABL HEI KUM LEI CHR                  | |# [face] POINT         | |
   |          CNL CMY RYU KEN KAZ NIN BRY JAC                  | |         Ryu           | | 176
   |          ZGF RFS DSM SGT JIN XIA YOS RAV                  | |  Costume  < Original >| |
   |          BSN BLR VEG JRI ASK LIL HWO STE                  | |  Colours  < Own col. >| |
   |          SKR BLK RLN IBK PAU LAW JUL BOB                  | |  Gems ooo < Attack   >| | 266
   |          GUY CDY PSN HUG KIN MAR CMG ..                   | +-----------------------+ | 272
   |          ..  ELN DDL MGM OGR BLC ..  ..                   | +-----------------------+ | 282
   |                                                           | |  [face] PARTNER  Ken  | |
   |          8 x 8 cells: 64 square, 6 apart (554 x 554)      | |  Costume / Colours /  | |
   |          centred in the 828 x 560 board area              | |  Gems, as above       | |
   |                                                           | +-----------------------+ | 434
   |                                                           | [picture] Stage  Dojo   > | 444-504
   |                                                           | [ Team and stage        > ]| 602-650
   |---------------------------------------------------------------------------------------|
   | (A) Save point   (B) Back                         Select saves the point fighter       | 720
   +---------------------------------------------------------------------------------------+
```

- **Regions.** Body x 24-1256, y 90-650. The pane is SFV's rule: `min(380·s, 0.4·body)` wide, 24·s from the board, shown
  when the body is at least 820·s wide; on a narrower window the pane goes and the board takes the width (the team
  page still shows the team). The board area is what is left (828 x 560 here).
- **Cells.** The game's layout trimmed to its occupied box, 8 x 8 for the shipped grid (`boards.txt` in the evidence).
  Pitch `min(areaWidth / columns, areaHeight / rows)`, tile = pitch - 6·s, the board centred in its area; empty cells
  draw nothing. A fighter the layout lacks goes on a row of its own under it; a damaged layout falls back to roster order
  eight across (SF4's board) (`PlaceOnBoard`).
- **Tile.** `v2::CardGround` square; the face (`FighterArt::Face`, 128 px, a cut-out with a soft edge) fitted 2·s
  inside. No caption (as SFV: at 64 px a 15·s name strip would leave a 45 px face); the focused fighter's name is in the
  pane and in Describe. Focus: `v2::Focus`. The stored fighter of the marked slot: the accent foot (3·s). A taken tile:
  `DrawCardBadge` "POINT" or "PARTNER" across its foot. Random: the "?" mark in `HeadingFont` at 0.7 of the tile, the
  text colour (accent when stored), as SF4's.
- **Team pane** (`pickpages::PaneEntries` lists it, `pickpages::LayOutPane` places it: the one layout drawing and the
  pad read). Heading "TEAM" (30·s). A block
  per slot the player fills, 152·s tall and 10·s apart, on `CardGround`, the marked slot's with the accent edge: the
  head (56·s: the board's face, the slot's name in caps, 12·s, the fighter's name in `HeadingFont`, 18·s) and three
  value rows of 30·s drawn by the library's row parts (`LayOutMenuRow` with the share of a row that cannot grow,
  `DrawMenuRow`: the label, the value between its arrows; a board's own row, `LayOutBoardRow`, is 48·s and grows,
  which two fighters' rows have no room for), the Gems row with its set's gems as category icons after the label. Then the Stage row (60·s, a card
  with the stage's picture) and, at the pane's foot, "Team and stage" (a `v2::Button`, 48·s). At 1280x720 that is 472
  of the pane's 560; where the pane is shorter (a larger Interface size) the blocks and the Stage row give way in
  height together, and a head's face and words follow its height. While a card of the board has the focus the pane
  shows the team as Select on it would make it (`pickpages::PickedOn`, the rule Select itself saves by: the marked
  slot's fighter, in the look remembered for them, with their gems); with the focus in the pane it is the stored team.
  A table of pairs' player has their one fighter's block.
- **Hints.** "Save point" / "Save partner" on A, "Back" on B; the status line names what Select does on the focused
  tile ("Select saves the partner", "Select swaps Point and Partner", "Random picks your point for each game").

### 2.4 Team page

```
   +---------------------------------------------------------------------------------------+
   | [< Back]  (mark)  RYU & KEN                                                           |
   |---------------------------------------------------------------------------------------|
   |  Point                         Ryu  >  |  TEAM                                         |
   |  Point costume              <  1  >    |  +-----------------------------------------+  |
   |  Point colour               <  1  >    |  |# POINT   [portrait]  Ryu  C1 · colour 1 |  |
   |  Partner                       Ken  >  |  +-----------------------------------------+  |
   |  Partner costume            <  2  >    |  |  PARTNER [portrait]  Ken  C2 · colour 5 |  |
   |  Partner colour             <  5  >    |  +-----------------------------------------+  |
   |  Gems                      Attack >    |  STAGE                                        |
   |  Stage           Mishima Estate  >     |  +-----------------------------------------+  |
   |  Floor                      <  2  >    |  |   stage card, 16:9, 380 x 214           |  |
   |  Done                                  |  +-----------------------------------------+  |
   |---------------------------------------------------------------------------------------|
   | (A) Select  (B) Back                              Left and Right change it; it is saved |
   +---------------------------------------------------------------------------------------+
```

- The rows are `GameMenu` value rows, 48·s each, as SF4's and SFV's look pages. Point and Partner open the board with
  that slot marked. Costume and colour step with Left/Right and Select opens the value panel with every value
  (`OfferSteps`): the game has no picture of a costume or a colour (section 4.4), so a grid of identical faces would be
  noise. Each fighter's Gems row steps the sets the table allows and opens the Gems page (`EMBER_GEMS.md`). Stage opens the stage page; for P2 its
  detail is "Only P1 chooses". Floor shows only for a stage with more than one (Jurassic Era Research Facility and The
  Half Pipe 2, Mishima Estate 3): "All floors" first, the default (the game's own stage select with no floor chosen: the
  battle starts on floor 1 and breaks through to the next floor after each round won by KO that does not end the match),
  then each floor (that floor only, as the game's select offers a chosen floor). A new stage starts on All floors. Done
  closes.
- The title is the team, "RYU & KEN" (`upperTitles` themes capitalise it).
- The pane is the team pane at the same width, its slots 96·s tall here, then the stored stage's card at the pane's
  width with its name under it.

### 2.5 Stage page

```
   |  [ ?  Random ] [ Jurassic Era ] [ Pitstop 109 ]   |  STAGE                            |
   |  [ Urban War  ] [ Half Pipe   ] [ Mishima Est. ]  |  +-----------------------------+  |
   |  [ Mad Gear   ] [ Blast Furn. ] [ Cosmic Elev. ]  |  | focused stage, 380 x 214    |  |
   |  [ Antarctica ] [ Pandora's B ]                   |  +-----------------------------+  |
   |   cards 196 x 134: picture 196 x 110 + name strip |  Mishima Estate · 3 floors        |
```

- The game's own stage-select order, three across (`selector_layout.emz` of stage_select): Random first, then JUR DET /
  UWZ HFP MSR / MAD BFU ELV / ANT PDB TRN, every stage the game has.
- Cards are as large as fit with all of them showing (SF4's rule): here 196x134, the stage picture's 16:9 core
  (`kStageCard`) over an ink strip with the name (15·s at most). The stored stage: accent foot and the "Saved" badge
  (SF4). Random's card: the game's own flaming question mark (`stage_icon_RND_fg.dds`) centred on the card ground (SF4
  also takes its Random stage picture from the game).
- The pane shows the focused stage larger, with its floors. Select stores the stage and returns to the team page (as
  both games: opened for the stage, the stage is the change).

### 2.6 Costume, colour and gems

- Costumes: `Fighter::costumes` (3, the guests 1), labelled "Costume 1" to "Costume 3".
- Colours: labelled "Colour N". The game builds its 64 colour swatches at boot (`0x620B0B`, RGBA floats;
  `ConsoleColours.cxx` fills the 16 the PC exe leaves blank), so they are not in any file. The sidecar can read them
  once the game has built them and hand the picker a chip per palette colour (a request to the shell branch, 2.9); a
  colour without a swatch (the costume's own colours) shows its number alone. Colour 1 is the costume's own colours; colours 2 to 59 are the palette
  ids 2 to 59 painted on the whole costume (`EMBER_PICKS.md` "Colours"); the picker shows whatever the catalog offers.
- Gems: a row per fighter and the Gems page, the editor and its searchable list (`EMBER_GEMS.md`).

### 2.7 Random

- The Random tile sits where the game has it (`#RN`, left of Guile). With Point marked, Select makes the point Random:
  the library's Random as in both games, rolled for each game, the partner kept (`FitPick` moves a partner that equals
  the roll to the next fighter). The point slot then reads "Random" over the rolled fighter's name in muted text, as
  SF4's title "Random Ryu".
- With Partner marked, the Random tile is shown disabled with the detail "Random picks the point fighter". A random
  partner, or a random team, needs the library to roll more than `pick.fighter` (request L3); until then the partner is
  always the player's choice.

### 2.8 The team on a room table

- **Built (L1, the library's team seat, its `docs/design/TEAM_SEAT.md`):** wherever Ember shows a player's pick (a
  table seat, an Arcade cabinet, a Members row, a post-match row) it shows the team as two equal faces side by side,
  each player's point at their own edge of the card (the left seat [point][partner], the right seat
  [partner][point]), the table card widened for them (its least versus card 740 px, from 632). SFxT supplies the
  team through the catalog (`GameCatalog::lineup`, `SfxtCatalog.cxx` `ShownTeam`, from the codec); the pictures are
  the picker's faces (`SelectionArt::Character`, `overlay::Pictures()`). The library names the team itself:
  "Ryu & Ken · Costume 1" (`room.lineup_names`, `room.lineup_look`, in every language), "Ryu & Ken" where the seat is
  narrow; the English overlay's reordered `room.seat_look` is gone. The table page's Ultra row reads "Partner" and
  steps the partner, skipping the point.
- Before it: one face per seat (the point's) and the caption alone carried the partner.

### 2.9 Empty and missing states

Nothing says "missing"; each state looks like a quieter version of the full one.

| State | Shown |
|---|---|
| A picture still loading | the card ground alone (the store's decoder thread has it; its texture comes a frame later) |
| A fighter's face missing | the fighter's name centred in the tile, 13·s, two lines at most (SFV's fallback) |
| The face archive unreadable | every tile named; one log line; nothing on screen beyond the names |
| A seat portrait missing | the board face in its place; with neither, the name large on the slot's ground |
| A stage picture missing | the stage's name centred on the card ground |
| No chip for a colour | the number alone |
| The game's layout unreadable | the roster eight across in id order, Random last (SF4's board) |
| Narrow window (body < 820·s) | no pane; the board takes the width; the team page lists the team in its rows |

## 3. Reuse

### 3.1 From the library, as it is (`ember_neutral`, which SFxT links)

`GameMenu` and its `MenuEntry`/`MenuAction`/value rows/value panel/status/hints/Describe, `MenuNavigation`,
`PressEntry`, `FitGallery`, `CardShape`, the `v2` parts (`CardGround`, `Focus`, `Box`, `Text`, `Button`,
`PanelGround`), `DrawCardText`, `DrawCardBadge`, `HeadingFont`, `Scale`, `ApplyTheme`, `ShellTheme`,
`EmbeddedReturnContext`/`SelectionStart`/`ForwardMenuAction` (the openings), `SelectionArt` (its cache, its worker,
EMZ and DDS decoding, crop to content; SFxT defines its members as each game does), the `SelectionLabels.hxx` seam,
`RandomFighter.hxx`/`RandomFighterPick` (the point's Random), and for the art pipeline `common/BoundedRead.hxx` and
`common/Inflate.hxx` (both header-only; used now).

### 3.2 Not usable, and why

- SF4's `FighterSelector`, `AppearanceGallery`, `Sf4SelectionArt`, `Sf4SelectionLabels`: SF4's side of the library
  (`EMBER_SF4_SIDE` in `cmake/ember-library/CMakeLists.txt`), built on SF4's pick meaning (Ultra, edition, custom
  content, `FighterCatalog`). `ImageInRect`, the 15-line "fit a picture in a box, or say it is loading", is defined
  there too.
- `SelectionArtD3D9.cxx` (SFxT draws with Direct3D 9) is listed for SF4 and the launcher only.
- SFV's picker is in SFV's repository; nothing of it can be linked. By nature SFV-specific: its pick space, loadout,
  costume codes, Tiny, ELEVEN, the UE object paths, the slanted-tile geometry. Generic in substance: the pane's layout
  rule and drawing (`LayOutBody`, `DrawPane`, `DrawCardGrid` in `SfvPickCards.cxx`), the per-fighter look memory and
  its store (`SfvPickMemory`, `SfvPickStore`), the page-stack openings (`OpeningFor`).

### 3.3 Decision

No third copy. SFxT's picker is new code only where SFxT is different, on the library's parts:

- **Implemented now (this step):** the art pipeline (section 4), which is SFxT's by nature (the game's own files).
- **UI step (after the shell branch):** `SfxtPickScreen` (pages and what each Select does), `SfxtPickBoard` (the board
  from `PlaceOnBoard`, tiles, taken badges), `SfxtTeamPane` (the two slots, the stage card), `SfxtSelection` (the
  `SelectionArt` members and labels over `ArtIndex`). Estimated 900-1,100 lines, against SFV's 4,000, because the frame,
  rows, panels, cards, focus and art cache are the library's and SFxT has no loadout, no shop pictures and no cutouts.
- **Written library-ready.** The team pane and the board's cell layout take no SFxT type (slots are
  `FighterPicture`s and strings; cells are `BoardCell`s), so they can move into the library as they are (L5), and SF4's
  and SFV's could then adopt them. Until the library owner decides, they live in SFxT's `src/ember`.

## 4. Art: the game's own pictures

Read at run time from the player's installation, never copied into the package or the repository, with `patch\`
overriding `resource\` (the community pack's layer; the Complete PC Fix v1.2 keeps the guests' data there).

### 4.1 Formats (verified on the Complete PC Fix v1.2 by reading the headers)

- **#EMZ**: 16-byte header ("#EMZ", a word not read, the expanded size, the body's offset, always 16), then a raw
  deflate stream (no zlib header) of exactly that size. Every inflated size matched its header (e.g.
  `stage_image_01_JUR.emz`: 524,503 bytes).
- **#EMB**: "#EMB", FE FF 20 00, 01 00 01 00, entry count at +12, table at +24 (always 32), names table at +28; each row
  is an offset counted from the row and a size; each name an absolute offset to a NUL-terminated string. Largest seen:
  502 entries (`title_resource_all.emz`).
- **A `.emz` name says nothing**: `chara_face.emz` and `chara_select.emz` are plain #EMB (already expanded in this
  release), `chara_select/selector_layout.emz` is plain text, `stage_select/selector_layout.emz` is an #EMZ of text.
  `SfxtArchive` therefore reads the magic. The library's `SelectionArt` only expands #EMZ (L2).
- **DDS** inside: DXT1, DXT5 or 32-bit BGRA (A8R8G8B8 masks), no mips, in every file the picker reads.
- `.gfx` entries are Scaleform movies ("CFX" + zlib); `.cdp` entries ("#CDP", 6,216 bytes) are the select screen's
  3D model placement, not pictures.

### 4.2 Roles and coverage

| Role | File (relative to a layer) | Entry | Picture | Coverage |
|---|---|---|---|---|
| Face (board tile) | `CMN/ui/common/chara_face/chara_face.emz` | `ws_face<NN>_<CODE>.dds` | 128x128 DXT5, cut out, soft edge | **55/55** |
| Seat portrait | `CMN/battle/chara/<CODE>/<CODE>.hud.emz` | `ch_face_1p.dds`, `ch_face_2p.dds` | 128x128 BGRA, the battle HUD's, 1P looks right | **55/55** (both) |
| Stage | `CMN/ui/pre_battle/stage_select/stage_image_<NN>_<FILE>.emz` | its one entry | 1024x1024 DXT1, brush-stroke vignette | **11/11** |
| Random stage | `CMN/ui/pre_battle/stage_select/stage_select_selector.emz` | `stage_icon_RND_fg.dds` | 128x128 BGRA flaming "?" | found |
| Fighter board | `CMN/ui/pre_battle/chara_select/selector_layout.emz` | (text) | 10x10 codes, `#BL`, `#RN` | 55 placed + Random, 8x8 box |
| Stage board | `CMN/ui/pre_battle/stage_select/selector_layout.emz` | (#EMZ text) | 4x4: RND JUR DET / UWZ HFP MSR / MAD BFU ELV / ANT PDB TRN | 11 + Random |

- The 55 include the five console guests (Mega Man MGM, Pac-Man PCM, Toro WHC, Kuro BLC, Cole CMG) and the twelve DLC
  fighters (Blanka, Cody, Guy, Sakura, Dudley, Elena, Lei, Jack-X, Bryan, Christie, Lars, Alisa). In v1.2 every one
  of these pictures is read from `resource\` (the faces in its one archive, the HUD archives under
  `resource\CMN\battle\chara`); `patch\` overrides none of them today, but the lookup honours it.
- `<NN>` is the game's own numbering (RYU 00, MGM 19, PCM 45, WHC 52, BLC 53, CMG 54), not Ember's id, so faces are
  found by code in the archive's names (`NumberedName`).
- The Cosmic Elevator is `ELV` in `const.lua` and `GOE` in its pictures: GOE is in no const.lua table, every other
  stage has a picture under its own code, and picture 02 shows the elevator's shaft over the Earth
  (`StageFileCode`).
- Every stage picture paints the same brush-stroke shape (x 288-1024, y 164-872 of 1024); the largest 16:9 part opaque
  in all eleven is x 400-1024, y 296-648 (measured on all eleven), which a card shows (`kStageCard`).

Evidence: `C:\Users\Kate\Desktop\sf4\notes\sfxt\picker-art\` (maintainer's PC, not the repository): `board.png` (the
board as the game's layout places the faces), `fighter-face.png`, `fighter-seat-1p.png`, `fighter-seat-2p.png`,
`stage.png` (the cards' crop and the Random icon), `boards.txt`, `manifest.tsv`.

### 4.3 What the game does not have

- **No larger fighter picture than 128 px** in any UI or HUD archive (all per-fighter DDS were listed): the game's
  select and versus screens show 3D models (`.cdp`, `<CODE>.sel.ema`). The pane draws the 128 px portrait at most at
  160·s, about 1.25 times; at 1080p and above that is 1.9 times and softer: accepted, and the reason the pane's
  portraits are not larger.
- **No picture per costume or per colour.** Costumes and colours are materials of the 3D model (each costume has six
  `<CODE>_<NN>_<MM>.obj.emm` files, meaning not verified); the swatches are built in memory at boot (2.6).
- **The select screen's own icon atlas** (`charasel_icon_default.dds`, 512x512, 52 fighters plus "?" and a silhouette,
  56 px cells; `charasel_icon_ex.dds` with Toro, Kuro and Cole) is not used: each icon has the game's bevelled frame
  painted in, which would sit inside Ember's card frame, and which cell is whose is only in the Scaleform movie
  `_chara_select_icon.gfx`. The named faces cover everyone without that.
- **Stage icons** (`stage_icon_<NN>_<CODE>.dds`, 128 px) are two layers (`_fg` over the base); alone, three are
  incomplete. Not used; the pictures are better cards.
- Pac-Man has three costume models in the game's files where `const.lua` gives the guests one (for the roster's
  owner: `costume_num` rules, not the files).

### 4.4 The pipeline (implemented)

- `SfxtArtFiles`: `Locate(gameRoot, "CMN/...")` (patch, then resource) and `FilesIn` (a folder's files, the patch's copy
  first); refuses paths that would leave a layer; no exceptions (error_code calls).
- `SfxtArchive`: `ReadGameFile` (at most 16 MB, expanded at most 32 MB), `Expand`, `Emb::Parse` (at most 4,096 entries,
  names at most 255 bytes; every offset checked from the end of the buffer), `ReadDdsHeader` (sides at most 16,384).
  Errors are values (`ArchiveError`: Missing, Unreadable, TooLarge, NotAnArchive, Corrupt).
- `SfxtPortraits`: `ArtIndex::Read(gameRoot, fighterCodes, stageCodes)` once, then `Fighter(id, art)`, `Stage(id)`,
  `RandomStage()`, each an `ArtRef` (file, entry, the part to show) for `SelectionArt` to decode. It reads only the face
  archive's names table and the stage folder's listing; the HUD and stage-icon archives are found by file.
- `SfxtSelectLayout`: `ParseSelectLayout` (at most 4 KB and 32x32, strict tokens) and `PlaceOnBoard`.
- Tests: `tests/ember/SfxtArchiveTests.cxx`, `SfxtArtIndexTests.cxx`, `SfxtSelectLayoutTests.cxx`, on archives and game
  folders the tests build (no game bytes in the repository), including every cut of an archive and every byte of one
  set to 00, 7F, 80 and FF.
- Developer tools: `SfxtArtProbe <game folder> <out>` runs the pipeline and writes `manifest.tsv`, each picture's DDS
  and `boards.txt`; `python -I tools/art/dump_art.py <out>` draws the PNG contact sheets (and `--self-test`).

## 5. Requests

### 5.1 To the library's owner (requests, not edits)

- **L1, two faces per seat. Resolved** (library `sfxt/lib`, `docs/design/TEAM_SEAT.md`): `GameCatalog::lineup` (a
  game says which fighters a pick shows; null for SF4 and SFV), `ui/Lineup` (`SeatLook::lineup`,
  `FaceSquare`, `DrawLineupPortraits`, `LineupName`), `DrawSeatScreen` for a lineup and `TableCardShape`'s faces. The
  maintainer chose two equal faces side by side over the partner inset in the point's corner first built; the library
  names the team.
- **L2, a plain #EMB.** `ui/SelectionArt.cxx` `ReadImage`: a file starting "#EMB" goes to `EmbImage` as an expanded
  #EMZ does. SFxT's faces archive is one; without this the faces do not decode in game. A few lines.
- **L3, Random for more than `pick.fighter`.** `common/RandomFighter.hxx` `RolledPick` and
  `session/RandomFighterPick.hxx`: a game hook, `GameCatalog::rollPick(Pick remembered, draw) -> Pick`, defaulting to
  today's roll; SFxT rolls the point, the partner or both from its own stored choice.
- **L4, Direct3D 9 art in the neutral set.** `ui/SelectionArtD3D9.{hxx,cxx}` out of `EMBER_SF4_SIDE` (it is already
  built for the launcher), so SFxT's overlay uses it instead of compiling the file into SFxT.
- **L5, shared picker parts.** Move `ImageInRect` from `ui/FighterSelector.cxx` to `ui/PickParts.{hxx,cxx}`; add
  `ui/PickPane.{hxx,cxx}` (the pane rule `min(380·s, 0.4·body)` at body ≥ 820·s, and the slot drawing) and
  `ui/PickBoard.{hxx,cxx}` (cells to boxes, centred, with Random), taking SFxT's library-ready versions; later
  `common/PickMemory.hxx` from SFV's look memory. Each game's picker then shares the frame of its board and pane.

### 5.2 From the shell branch (`ember/shell`), for the UI step

- `SfxtShell` (`ShellGame`): `DrawSelection` calls the picker; `StepSelection` steps the partner for `Ultra` and the
  point's colour for `Appearance`; `AddPick` writes `picks::ToPick(team)`; `FillView` fills the summary from the team.
- `SfxtProduct`: the `ShellTheme` the picker draws with (no colours of its own) and `roomFacesArePicks = true`.
- The overlay host: a `SelectionArt` with a D3D9 uploader (L4) and the game's folder as `gameRoot`; `ArtIndex::Read`
  on SelectionArt's worker or at the overlay's start, off the game thread.
- The game's 64 colour swatches once built (2.6), if the colour chips are wanted.
- The per-fighter look memory and the stored team in SFxT's settings (`SettingsWriter`), as SFV stores its picks.

## 6. Open questions for the maintainer

1. **Random partner before L3.** Recommended: Random picks the point only, the partner is always chosen. Alternative: a
   Random partner rolled once when chosen and shown at once (not hidden, not per game, unlike both games' Random).
2. **Floors.** Decided 2026-12-04 (coordinator, after the original game's rule; reversible): a Floor row for the three
   stages that have more than one, All floors by default (floor changes on), then each fixed floor.
3. **Names on board tiles.** Recommended: none, as SFV's board, so faces stay 64 px at 720p; names in the pane and in
   Describe. Alternative: SF4's name strip, faces about 45 px.

## 7. As built

The picker of sections 2 and 3, on the shell branch, with the shell unchanged (`SfxtShell` forwards to `SfxtPicker`).

| File | Lines | What it is |
|---|---|---|
| `src/ember/SfxtPickPages.{hxx,cxx}` | 173 + 393 | What each page lists and does: the board's entries, the slots and the swap rule, the team page's rows, the stage cards, the openings. No ImGui call. |
| `src/ember/SfxtPickDraw.{hxx,cxx}` | 48 + 337 | The board's tiles, the team pane, the team page's pane, the stage cards. |
| `src/ember/SfxtSelectionScreen.{hxx,cxx}` | 45 + 199 | `SfxtPicker`: the shell's four pick seams, the menu, the runtime's Random. |
| `src/ember/SfxtPictures.{hxx,cxx}` | 115 + 198 | The game's pictures as textures (below); `overlay::Pictures()` keeps the one store. |
| `src/ember/SfxtDds.{hxx,cxx}` | 31 + 152 | DXT1, DXT5 and BGRA decoding of only the part a card shows. |

About 1,690 lines with their headers, against section 3.3's estimate of 900 to 1,100: the picture store and the
decoder (about 500) stand where `SelectionArt` was to be. The interim picker (value rows on one page) is gone; `SfxtPickStore` gained Random, a Random stage and the look memory,
`SfxtCatalog` the Random stage, `SfxtSelectLayout` `ReadBoard`. Tests: `tests/ember/SfxtPickerTests.cxx` (the board's
layout shape under the pad, the slots, the swap rule, Random, the team and stage pages, every roster fighter in both
slots through the codec, the openings, the pick file), `SfxtPicturesTests.cxx` (decoded off the frame, the textures'
time budget, missing pictures, a new device, the warming, on game folders the test builds), `SfxtDdsTests.cxx`.

### Departures from sections 2 and 3

- **Pictures do not go through `SelectionArt`.** The library this build uses opens no plain #EMB (L2 has since landed
  on the library's branch), and `SelectionArt` would decode each 1024x1024 stage picture whole through WIC to keep a
  quarter of it. `SfxtPictures` reads the entry with `SfxtArchive`, `SfxtDds` decodes only the card's blocks (a stage
  card is 312x176), and the library's D3D9 uploader makes managed textures; a new device lets them go
  (`DeviceGeneration`). `SelectionArt`'s game members answer from the same store, so the shared screens (the player
  card, a seat, Profile's mains) show the same faces. Memory is bounded by the roster: 55 faces of 128x128, 10 stage
  cards and the random mark, about 5.9 MB.
- **No decoding in a frame.** The store has a decoder thread (`JobThread`): its first job reads the game's art (names,
  folders, both boards), then it reads and decodes each picture asked for, in order; a frame only makes the decoded
  pictures' textures, for at most 4 ms (`kUploadBudget`, at least one). While the shell is shown the store asks for
  every picture the picker shows, so the board's first opening decodes nothing. Before (to e0342750) a frame decoded up
  to eight units itself (a face one, a stage four): 5.5 to 6.5 ms in the busiest frame on a quiet laptop, but 160 ms on
  the desktop beside two other copies and 305 ms when three copies started at once (EMBER_NETPLAY_RUNS.md part 9,
  "Day"): one stage picture is 40 to 55 ms of a busy PC, more than a frame, so a time budget alone would not have held.
- **The team pane shows the board's face, not the HUD portrait** (`Seat2P`): one kind of picture, bounded with the faces,
  and nothing to read as the focus moves over the board. The HUD portraits stay indexed (`ArtIndex`) for L1.
- **A seat shows the face for Portrait and Character alike**: `Character` cannot know the seat's side, and the face looks
  ahead. The product's pictures are faces (`PictureShapes{128, 128, portraitIsFace}`), so no frame enlarges one past
  twice its pixels. The partner's face stands beside it (L1, 2.8); the library's caption names the team.
- **The pane is always shown**, `min(380·s, 0.4·body)`: it holds the slots and Team and stage, which a narrow window
  would otherwise lose.
- **Stage cards are as large as fit** (`FitGallery`: 4 across at both sizes, about 200 px wide at 1280x720), in the game's
  stage-select order read across, rather than in its 3-across grid.
- **Marking a slot focuses its fighter.** Saving the point marks the partner, on the partner's card, so keeping the
  partner is one press; the team page's Point and Partner rows return to the board with that slot marked.
- **A Random point is no fighter on the board**: the last roll stands for no card, so it is no taken tile, and the
  partner may be that fighter. The point slot reads Random over the roll.
- **Random stage.** The catalog's `randomStage` is the library's 255; P1's Ready resolves it by the roll to a Versus
  stage, each as likely, on all its floors (`SfxtCatalog` `ResolveStage`). Stored as `"stage": "random"`.
- **Gems sit under a Match heading with the stage and floor** on the team page; colours are numbered "Color N" (the
  shared catalog's word), without chips (2.6 needs the game's swatches from the shell).
- **Missing art.** A board tile names its fighter; elsewhere (a slot, a stage card, the pane) the ground alone, since the
  name is already beside it. An unreadable layout gives the roster eight across with Random last. `SFXT_ART_ROOT` points
  the store at another folder for this check.

### The focus jump in a room

Cause: the library's `ApplicationShell::DrawScreen` (`src/ui/ApplicationShell.cxx`, the `forwarded.kind ==
MenuAction::Close` branch) returns from the selection screen and, for any player seated in a room, puts the focus on
Ready (`nav.Prefer("ready")`). That suits a picker opened for the fighter; one opened from the table page for one change
(Stage, the partner, the costume) closes back onto Ready instead of the row the player came from. Out of a room nothing
moves the focus, which is why it "works" there. Seen with this picker too: P1 chooses a stage from Table options, the
picker closes, the focus is on Ready up. The SFxT side cannot keep the row: Close is the only way an embedded screen
hands control back. The library change: keep the opening (`selectionOpenOn_`) for the selection's lifetime instead of
resetting it after `SetEmbeddedReturn`, and prefer Ready only when it was opened for the fighter (`Board`, `Roster`,
`LookUltra`); otherwise `nav.Return()` alone, which keeps the table page's own focus.

### What the requests would change

- **L1, two faces per seat** (done, 2.8): the point and the partner side by side, from the faces `SfxtPictures`
  already decodes. The HUD portraits (`Seat1P`/`Seat2P`) could still face each seat's way; the faces look ahead.
- **L2, plain #EMB** (landed on the library branch): with it and WIC's DDS decoding under Proton, `SfxtPictures` could
  become `SelectionArt` requests, if the stage cards' memory (a whole picture each) is acceptable there.
- **L3, Random for more than the fighter**: the partner's Random card would become choosable, and `NoteRandom` would
  hand the runtime both rolls; the board's rule stays.
- **L5, shared picker parts**: `FitBoard` and the slot drawing take no SFxT type and could move as they are.

## 8. Costumes and colours (docs/design/EMBER_COSTUMES.md)

The team page's rows per fighter are Fighter, Costume (Original, Swap, Alternate), Colours (Own colours, Second colours,
Custom 1 to 3) and Customize colours (the game's own editor for that fighter). While one of a fighter's rows has the
focus the pane shows that fighter's look as SF4's and SFV Ember's look pages do: the costume's full-body picture from the
automatic pass (the card ground until the pass has reached it), the fighter, the costume and colours, and for a custom
colour its ten chips from the player's save. The faces stay on the board, the team pane and the seats. The board's pane has the same Costume and Colours rows
(2.2), without the picture: the look's full-body picture is the team page's.

