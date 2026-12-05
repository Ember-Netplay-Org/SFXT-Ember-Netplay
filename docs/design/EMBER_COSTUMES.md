# Costumes and custom colours in SFxT Ember (as built)

Status 2026-12-03, branch `ember/costume-previews`. The feature the study (`EMBER_COSTUME_PREVIEWS.md`) prepared, built
to the maintainer's decisions of 2026-12-03:

1. Custom colours are the player's, edited in the game's own Customize editor opened from Ember, kept in the game's save
   (3 costumes x 3 custom slots x 10 palette ids per fighter), part of the player's pick, and drawn by both machines in
   the battle: the ten ids of every fighter wearing a custom colour travel with the seat's pick.
2. A seated player who is not Ready may open the editor from a room; Ready or a starting match refuses it.
3. The opponent sees only the base outside the battle: the seat's faces and the costume's name, never a colour.
4. The faces stay on the board, the team pane and the seats. The costume pictures are full-body figures, like SF4's and
   SFV Ember's look pictures, one per fighter per costume in the costume's own colours, taken by the automatic pass.
5. (2026-12-04) The pictures are cut out: the figure on the pane, with no editor wall behind it (section 6.2), for the
   default colours only; a custom colour stays as its chips beside the picture. The walled picture is the fallback.
6. (2026-12-05) A custom colour has its own picture once the player has left the editor on it (section 5.1): as they
   leave, Ember enters the editor again for a moment and takes the picture of those colours there. The pane shows it
   while the save holds the colours it shows; a slot without one shows the costume's own picture, as before. The chips
   stay under it either way.

## 1. What the player can do

- **Team page** (picker, `EMBER_PICKER.md` 2.4): for each fighter a Costume row (Original, Swap, Alternate; the console
  guests have Original alone), a Colours row (Own colours, Second colours, Custom 1, Custom 2, Custom 3) and
  **Customize colours**. While a row of a fighter has the focus, the pane beside the rows shows that fighter's look as SF4's
  and SFV Ember's look pages do: the costume's full-body picture, the fighter, "Swap · Custom 2", and for a custom colour
  its ten chips (one per colour cluster, from the save; an empty chip is a cluster left in the costume's own colour, a dot
  in it the costume's second colour). Focus on the match rows shows the team and the stage as before.
- **Customize colours** hides the shell and opens the game's editor on that fighter, costume and custom slot (the colour
  row's slot, or Custom 1): the game has the pad, keys and mouse. The player edits as in the game; Back leaves the editor
  and the game saves as it is left; Ember takes the game back to its main menu and the shell is on the team page again,
  the fighter wearing the edited costume in the edited custom slot ("Colours saved: Swap, Custom 2" on the status line).
  F10 in the editor is Ember's way back (the game's own Back: it saves).
- **In a room**: allowed while seated and not Ready ("you are Ready: take it back to change your colours" otherwise, and
  "the match is starting" once the table is past Waiting). While the player edits they are not Ready, so no match can be
  granted; the helper keeps running and the room sees them as before (the library has no neutral "away" presence, so
  none is sent). A kick or a closed room shows when they come back.
- **The battle** draws every fighter as its owner chose, on both machines, from the room's data alone.
- **The table** names the team and the costume, "Ryu & Ken · Swap"; nothing of a colour.

## 2. The colour model (package A)

The game's own select offers five colour choices per fighter (CharaSettingWnd vf45, row 5): its colour 1 and colour 2 and
the costume's three custom slots. What it sends for each, in the battle request's chara info (colour file at +0x08, ten
int32 palette ids at +0x28), is what Ember sends:

| Pick colour | Shown as | Colour file | Block (+0x28) |
|---|---|---|---|
| 0 | Own colours | 1 | ten 0 |
| 1 | Second colours | 2 | ten 0 |
| 2, 3, 4 | Custom 1, 2, 3 | 1 | the save slot's ten ids |

A block id is drawn per colour cluster (`<CODE>_<NN>.color_cluster.lua`; the applier S 0xBE7110 / C 0xBE2500 loads files
01 and 02 for every costume): id 0 is file 01's colour of that cluster ("Normal 1"), id 1 file 02's ("Normal 2"), ids 2
to 63 the Customize palette's entry id - 2. Under colour file 2 the game turns every id 0 into 1 (S 0xB0D440). The runs
that settled it are in section 9. The integration line's painted colours (file 2 with one id on every cluster, 58 of
them) are gone: a one-colour fighter is a custom slot the player paints in the editor.

**Costumes** (const.lua `costume_num`: 3 for the 50 regular fighters, 1 for the five guests) are, as the request counts
them, 1 Original (`ID_CHM_0200`), 2 Swap (`ID_CHM_0204`), 3 Alternate (`ID_CHM_0203`) (name table S 0xF99BF0 /
C 0xF93BF0). `DLC::CharaCostumeAuthorizedFlags` (holder S 0x11CE63C / C 0x11C8434) gates Swap and Alternate in the
game's menus only (bits 9 and 10 of the fighter's word, set from DLC licences; the community pack's licences reach Swap,
not Alternate, which is why the editor offered "Original" and "Swap"); the battle's loader checks nothing and every
costume's files are in the data (`extract_roster.py --check`). Since 2026-12-04 (the maintainer: everything stays
unlocked) the sidecar authorizes every costume the data has at the words' fill (`src/sfxt/CostumeLicences`: bits 0-2
copied to 8-10 after C 0x7DFAD0 / S 0x7E4710), so the game's menus, the editor's costume pages included, offer all three.
Ember offers all three in a pick, as the integration line already did; the automatic pass shows a costume by the editor
manager's own call. `data/pick-space.json` says `colours: 5` and names the costumes.

## 3. The pick and the payload (package B)

`src/ember/SfxtLook.*` is the look model (colour choices, the colour file each sends, a palette's rules, the costume
names); `src/ember/SfxtPick.*` stays the only codec to the library's `selection::Pick`, and now to the seat's payload:

- `SfxtFighter` carries `palette` (ten ids), ten 0 for Own and Second (`PaletteFits`).
- The payload is 20 bytes, the point's ten ids then the partner's (`ToPayload`, `FromSeat`); `ValidSeat` checks the
  size, every id 0..63 and the palettes against their colours. It is the catalog's `validSeatPayload`
  (`seatPayloadBytes` 20, `SfxtCatalog.cxx`).
- The supplier is `GameState::SeatPayloadFor(pick)` (`SfxtGame.cxx` -> `costumes::PayloadFor`): for the pick the runtime
  actually sends (a Random roll's fighter included), each custom colour's ten ids read from the save at that moment.
- The battle reads both seats' picks and payloads from the room's match data (`RoomBattle::RoomMatchNow`,
  `MatchData::seatPayload`) and `BattleLaunchFromRoom` builds the launch from them alone: nothing of the local save
  enters a battle, so two machines build the same request whatever their saves hold (`room_launch_test`).
- The library seam: branch `sfxt/lib` c980e7dae (interface), b53bfca7a (wire, authority, runtime), 5e28e6d68 (tests).
  It fits as it is: a payload goes with each Ready; an edit made while seated and not Ready goes with the next Ready.

## 4. The save (package C)

`src/game/CustomizeData.*` reads the game's loaded structure, never the save file: the save data manager
(`versus.saveDataManager`) +0x28 is `CharaCustomizeData`, whose `std::map<std::string, int32[3][3][10]>` (head +0x38,
size +0x3C; node key +0x0C, value +0x28, isnil +0x191) is walked through a `MemoryReader` (the process through
`ReadProcessMemory`, a test's fake), bounded and checked (ids 0..63 as the save's own check). The change notification is
a detour of the editor's commit (S 0xB5AF10 / C 0xB562F0, Set's only caller): it reads the fighter's record before and
after and counts a commit that changed it (`CommitsSeen`), logging each changed slot's ten ids. The palette's 64 RGBA
floats (S 0xFC6C20 / C 0xFC0A20, built at boot) give the chips.

## 5. The editor journey (package D)

`src/ember/SfxtCustomizeFlow.*` (pure): `EditorJourney` is the player's visit (Opening, Editing, Returning).
`src/ember/SfxtCostumes.cxx` feeds it and carries out what it asks, and owns the chosen fighter's lifetime: chosen when a
visit starts, cleared when it ends however it ends, so the game's own Customize keeps its select.
`src/game/CustomizeEditor.*` (hooks) and `MenuFlow` carry it out in the game.

1. The main menu enters the mode as the Customize window's row 2 does: `OnMenu(8, -1, -1); OnMenu(3, 14, 10)`
   (`MenuEntry::Customize`, screens `EnteringCustomize`, `Customizing`). The first-visit help pages are marked seen in
   memory first (CharaCustomizeFlag +0x34): Ember lands in the editor itself, and the pages explain a select the player
   never walks.
2. The mode never shows its select (since 2026-12-04; before, Ember confirmed the select with an in-process press and
   rewrote its cursor fighter, and the select stood on screen about four seconds with its cursor anywhere). The mode's
   start (`CharaCustomize::ModeEvent` slot 1, S 0xB85C00, C 0xB80FD0) is noted, and while a fighter is chosen
   (`ChooseFighter`) one flow redirect (`CustomizeEditor.cxx`, `EditorRow`) takes the mode's first step
   `CustomizeChara Launch Init` as the select's way into the editor, `CustomizeCharaSelect Transit Menu`, writing the
   chosen code into the mode's std::string at +0xE0 first, as the select's `CharaSelect::Finished` handler (S 0xB85750)
   would; `CharaCustomize::Created` (S 0xB84F70) hands that string to the editor, which loads the fighter itself. The rest
   of the Finished handler is the name plate's (its text and its `ins_set` fade-in): the editor opens without it.
3. In the editor Ember turns the editor's own costume and slot pages (in-process presses 0x200 and 0x800) until the
   manager (`this` of its per-frame state, S 0xBC71E0: costume +0x50, slot +0x54) shows the player's costume and slot,
   so the editor's windows say what it shows. A costume its pages do not offer (none since the costume flags are
   widened, section 2; before, Alternate) is given up after a round of pages: the editor opens the slot on the costume
   it shows, and the edit the player saves is what the picker takes back. (The manager's own call, vtbl[0] S 0xBC8750
   `thiscall(manager, costume, slot)`, shows any costume's model but leaves the windows on the old costume and slot,
   where the player's presses then go nowhere: seen with Kazuya.)
4. The player edits. Back at the editor's top level commits (saves); the same redirect takes the editor's way back to the
   select, `CustomizeCharaMenu Transit CharaSelect`, as the select's way out of the mode,
   `CustomizeCharaSelect Transit Terminal`: the mode ends and the main menu is built. The shell is back on the team page
   with the look updated (`SfxtPickPages WithEditedColours`: the slot whose ids changed, preferring the one shown last).
   F10 during a visit is one Back press in the editor, the same way out.
5. While the player is in the mode the runtime's main menu is not in front: the shell steps away after its usual half
   second, Start does not open it, the keys and the mouse are the game's.

### 5.1 The picture of the player's colours (2026-12-05)

Kate: "costume preview save function for custom outfits and colors". A custom slot's picture is taken in the visit
itself, as the player leaves, the only time the game is in the editor on the player's own word:

- While the editor shows a custom slot whose colours have no picture yet (the folder lacks its key: fighter, costume,
  slot and the ten ids the editor holds as decided; ten 0 ids are the costume's own colours and its own picture), the
  journey notes that the visit owes a picture. The note is kept from the last frame the editor ran, so a frame it skips
  before the Back does not drop it. The picture is of the slot the editor shows as it is left: a slot edited before the
  player turned to another keeps its chips until a visit leaves on it.
- The player's Back saves and leaves the mode as always. Once the main menu takes input, the journey (`EditorJourney`,
  stage Picturing) enters the mode again the way the visit did (the fighter still written, straight into the editor),
  turns the editor's pages to the costume and slot it was left on, in picture mode (no cluster pulses, the button guide
  hidden after every editor frame, the shown slot's preview its decided colours), waits `kSettleFrames` (100, as the pass
  did) on them, and asks for the picture: `preview::LookGrab` over three presented frames (the cut-out, section 6.2),
  handed to the folder's writer as `<CODE>-<costume>-c<slot>-<ids>`. Then Ember's Back leaves the mode. Once a visit;
  F10 does the same. A step that goes wrong (the game elsewhere, another fighter, a costume its pages do not reach, no
  picture in `kOpenTimeoutFrames`), F10 or the player's own Back while it is under way gives the picture up and leaves.
- Not the editor's Back turned round: the first build had the flow redirect give the editor's Back the select's way into
  the editor (`CustomizeCharaSelect Transit Menu`). The game run (2026-12-05) showed that taken from the editor itself it
  ends the mode instead (`CustomizeChara Transit Back`), so the picture needs the second entry.
- The slot keeps one picture: writing it removes the slot's older ones (other ids). Colours edited in the game's own
  Customize have no picture until the next visit leaves on them: the name carries the ids, so a stale picture is never
  shown. A slot that already has its picture leaves the editor at once.
- The pane (`SfxtCostumes PictureFor`) shows the slot's picture while the save holds its ids, else the costume's own.
  The opponent still sees no colour outside the battle.
- Open, from the journey's review (2026-12-05), both older than the picture: Returning presses Back with no limit
  while the game stays in the mode (a mode that ignores Back keeps the shell hidden), and Editing takes 20 frames
  without an editor frame as the editor left (a load or dialog longer than that inside the editor would be backed
  out of). Neither was seen in a run.

## 6. The automatic pass (package E)

**Removed 2026-12-04.** The pass drove the game into Customize under the shell (its presses played the menus' sounds
behind Ember, and the game did not answer the player). Nothing takes pictures now: the pictures the pass took ship in
the package instead (`assets\looks`, each of the 155 looks' fitted picture and cut-out, 6.9 MB, with the stamp of the
game data they were taken from), and SfxtLookCache fills the player's folder from them as it opens. The folder's stamp is
the drawn game data (`sfxt::ReadDrawnDataFingerprint`: not the voice language or the guests, which change nothing drawn).
The cache, the grab and picture mode stay for the picture taken as the player leaves the editor (section 5.1). As it was:

`src/ember/SfxtCostumePass.*` (pure scheduler) and `SfxtCostumes.cxx`:

- Runs while the shell is shown, the player's seat is free (out of a room, or seated and not Ready, no match on its
  way) and no visit is under way. Meanwhile the game is in the Customize mode under the shell, and the runtime is told the
  main menu is in front (`PassHoldsGame`); a match granted meanwhile waits in RoomBattle (`Deferred`, which asks the game
  itself) while the pass steps aside: Back presses to the main menu, then the next picture when it may run again.
- For each fighter and costume: the driver opens the editor on it, picture mode (CustomizeEditor; since 5.1 it keeps
  the slot's decided colours instead) zeroed the shown slot's preview ids (the costume's own colours), the ten cluster
  flags (no pulse) and hides the button guide (the
  "Default Palette" hint; guide vtbl[13](-1)); after `kSettleFrames` the look is grabbed (`preview::LookGrab`, over
  three frames for a cut-out, section 6.2), framed by the rule (6.1) and written as
  `<settings>\looks\<CODE>-<costume>.png`. The player's decided colours are never touched (the commit saves only
  those), and leaving picture mode puts every preview back. A grab left unfinished (the pass steps aside, or the
  player's visit takes the mode) is asked for again once the look has settled anew (`CostumePass::Retake`).
- Only the grab is the game thread's (it reads the frames the game draws). The sources then go to the folder's writer
  (`SfxtLookCache`, one owner: a thread of its own, at most two jobs at once), which encodes and writes the cut-out, the
  source and the picture, makes the backdrop and recrops after a new framing rule; the game thread keeps the index and is
  told when each look is written (`TakeWrittenLook`; the pass's `Captured` waits for it). Files are written whole (a
  temporary file renamed). Before 2026-12-04 the encodes ran in the present: 76-95 ms menu frames every 2-3 s.
- The order: the stored team's fighters and the remembered ones first, then the roster. A look the editor does not show
  in `kLookTimeoutFrames` is given up (logged; the next start tries again).
- The cache: `looks\stamp.txt` holds the game data fingerprint with the roster's and the picture format; another stamp
  empties the folder. At most 64 MB.

### 6.1 The framing rule (after Kate's "some of the costumes need different crops")

One fixed crop rectangle did not fit the roster: wide or crouched figures were cut at the sides (Hugo, Kuma, Jack-X,
Rufus, Zangief's Swap and Alternate, Marduk, Blanka, Yoshimitsu's sword, Vega's claw) and small ones were lost in an
empty frame (Kuro, Toro, Pac-Man, Mega Man). The pictures are now framed by one rule (`src/preview/LookFit`, owned by
the picture cache `SfxtLookCache`), not by a table of offsets:

1. **The grab** is the editor's whole model side of its 16:9 stage (`kSourceBox`: from its panels' edge to the stage's
   right, top to foot), at most 540 rows, kept as `<CODE>-<n>.src.png`.
2. **The backdrop** is static and drawn pixel for pixel the same in every grab (checked: 0 difference outside the figure
   between Ryu's and Ken's pictures). Once every look is taken it is the per-pixel mode of up to 48 grabs spread over the
   roster (`backdrop.png`; a pixel no value repeats in, such as the letters of the name tag, is unknown and counts as
   nothing).
3. **The figure's box** is what differs from the backdrop by more than 24 in a channel above the editor's floor (97 % of
   the grab; below it are only the floor's specks), weapons, hair, tails and held props included, the backdrop evenly
   darkened (a shadow) left out; the pixels are joined across gaps of up to 6 and the part with the most of them is the
   figure (the name tag's letters and specks stand apart).
4. **The fit** into 256x320: one standing scale (a standing figure is 62 % of the grab's height and fills the room
   between a 6 % head margin and a 5 % foot margin), the feet on one baseline, centred across on the box (not on the
   model's origin); a figure wider than the room inside 3 % side margins or taller than the room is scaled down to fit
   whole; one shorter than 60 % of the room is scaled up to 60 %, at most 1.6 times the standing scale. The window stays
   inside the grab across where the grab is wide enough (shifted off the box's centre rather than repeating the grab's
   edge: Ogre's wings).
5. **Doubt**: a box at the grab's left, right or foot edge is logged and fitted as found (the grab already spans the
   editor's whole model side, so there is no wider grab to retry with); no box, or one under 2 % or nearly the whole
   grab, is logged and framed as the standing figure at the model's place.
6. **Cache**: `stamp.txt` holds the game data and the grab format (another takes the looks again); `crop.txt` the rule's
   version (another recrops every picture from its sources, two a frame, seconds). Before the backdrop is known a walled
   picture is framed as a standing figure at the model's place; the picker decodes a recropped picture again
   (`PicturesRevision`).

Rules 1 to 3 frame the walled grab. A cut-out (6.2) needs none of the backdrop's machinery: its box is its coverage.

### 6.2 The cut-out (as built 2026-12-04, after Kate's "Looks good just needs review for the cutouts")

The pictures show the figure alone, as SF4's and SFV Ember's costume art does, made on the player's machine from their
own game by drawing one frame's figure over two flat grounds: no model, no pre-made pictures, nothing of Capcom's art
shipped. `preview::LookStyle` is the one choice (`kLookStyle` in `SfxtLookCache.hxx`): `CutOut` (built and the default)
or `Wall` (the pictures before 6.2; its grab format 2 keeps an old cache valid).

1. **The frames** (`preview::LookGrab`): the frame the pass asks for gives the walled source (`kSourceBox`, as before,
   kept as `<CODE>-<n>.src.png`) and arms the two-backdrop grab (`src/preview/TwoBackdrops`); the next frame learns the
   scene target (the target of its last depth-tested draw); the one after is grabbed.
2. **The grabbed frame** (draw hooks on the device's SetRenderTarget and four Draw calls, untouched while nothing is
   armed). The editor draws its scene into an offscreen target: four backdrop draws with depth testing off (the wall,
   the poster with the fighter's name, a texture, the floor's multiply shade), then the figure from its first
   depth-tested draw on (20 to 42 draws), then the post-processing reads the target (a downsample chain, a blur) and
   composites it 1:1 onto the back buffer, then the UI. In the grabbed frame:
   - the backdrop's draws are left out (so the name tag goes with them: it is the poster, backdrop draw 3, not one of
     the figure's draws as the experiment below guessed);
   - every figure draw is drawn twice more, into two targets of Ember's cleared black and white, each with its own
     depth buffer, multisampled 4x (the first of 4x and 2x the device has for the format and D24S8);
   - when the game leaves the scene target both are resolved and read, and the black one is resolved into the scene
     target (unless the game's own target is multisampled), so the game's post-processing finishes the same
     anti-aliased figure;
   - the back buffer is read right after the composite's draw, before the UI (the ink swirl and the panels are UI).
3. **The solve** (`preview::SolveCutOut`, pure): alpha = 1 - (white - black), the mean of three channels; colour = the
   finished back buffer (the game's own tone, grade and bloom) less the grade's lift of black where the ground shows
   through. The lift is measured per frame as the median finished colour of the bare pixels: (18, 12, 20) in the
   editor. No tone curve is fitted or kept: the colour is the game's own. Light added rather than laid over (bloom
   around Yoshimitsu's sword, Rufus's halo, Raven's neon, Jack's lamp) keeps its colour at low alpha: premultiplied
   light that reads as a glow. Kept as `<CODE>-<n>.cut.png` (RGBA, premultiplied) of `kCutOutBox`: the scene has no
   panels, so the box reaches from the stage's centre to its right and Hugo's leg is not cut by the panels' edge.
4. **Edges**: multisampling, not a 2x render: it changes no viewport, scissor or shader, and the resolve gives exact
   coverage. With the game's scene target not multisampled (every run so far) it is replaced by the resolved figure;
   were it multisampled, the game's own scene would be finished as it is and alpha would come from Ember's 4x pair (the
   log names both: "4x (the scene 0x)"). Not seen: `MSAA=4x` in the game's config left the back buffer and the
   editor's scene target unmultisampled, so the second branch has not run.
5. **The fit**: the box is every pixel covered from `kCoverageFloor` (8 of 255) up (`preview::CoverageBox`), exact, glow
   left out; the same framing rule (4 of 6.1) fits it; the window's part outside the grab is clear
   (`Outside::Clear`), so a figure whose feet the editor's camera cuts (Kuma, Pac-Man, Blanka, Bob) ends there instead
   of being smeared down. The picture is written straight-alpha RGBA (`preview::Straighten`) for the picker's blend; a
   glow takes its brightest channel as alpha.
6. **The fallback**: a look whose cut-out cannot be made (the hooks refused, the frame was not the editor's, a target
   could not be made or read) keeps its walled source and shows the walled picture, logged with the reason; `Wall`
   style takes every look walled. The cache: grab format 3 (`GrabFormat(LookStyle)`), framing rule 5.
7. **Cost**: the grab adds two frames and 75 to 195 ms of work a look (mean 104 ms on the laptop, 172 ms on the
   desktop); the pass took 389 s for 155 looks (371 to 380 s walled). The folder holds 72 MB.

## 7. The picker (package F)

See section 1. Costume pictures come through the picker's store (`SfxtPictures::Look`: decoded within the frame's
budget, at most 12 kept); a costume the pass has not reached shows the card ground alone. The look pane draws the
picture standing on its foot, centred, in a 4:5 box as tall as the pane allows after the words (at 1280x720 about
264x330, at 1080p about 304x380): a cut-out on the pane itself, as SFV Ember's pick page draws its fighter (no card, no
glow, gradient or floor), a walled picture on the card ground. A custom colour shows its own picture once one is taken
(section 5.1), else the default colours' picture, with the slot's chips under it either way. Theme colours only.

## 8. Addresses

Rows of `src/game/BattleAddresses.inc`, group `costume` (both exes, `tools/check_addresses.py`): `commit`, `editorFrame`,
`modeStart`, `paletteRgba`. Field offsets are constants in the module that reads them, as
VersusLaunch's are (CustomizeData.hxx, CustomizeEditor.cxx).

## 9. Runs and log

All on the laptop (Proton Experimental with DXVK, Community v1.2, clang cross build of this branch against the library's
`sfxt/lib`), rig `~/sf4/scratch/sfxt/costumes`, one copy unless said. Pictures through `SFXT_GRAB` (the frame read from
the game's own device). Copies of the telling ones in `notes\sfxt\costumes\` (outside the repository).

### A. The colour model (2026-12-03, developer launches, VS screen grabs, `colour-vs-sheet.png`)

| Run | Side 1 (Ryu, Chun-Li) | Side 2 | Seen |
|---|---|---|---|
| c1 | file 1, ten 0 | file 2, ten 0 | own colours (white gi, red headband; blue qipao) against the second colours (navy gi, yellow headband; red qipao): two distinct built-in looks |
| c2 | file 1, ten 1 | file 2, ten 0 | identical: id 1 is the cluster's file-2 colour, so "Normal 2" on every cluster is the second colours |
| c3 | file 1, ten 4 | file 2, ten 4 | identical: with a block the ids decide every cluster whatever the file |
| c4 | file 1, Ryu 4.5.2.3.10.12.0.1.6.7, Ken 0.1.0.1.0.1.0.1.0.1 | the same under file 2 | identical: each cluster drawn by its own id (red skin, blue hair, ...; Ken's clusters alternating own and second) |
| c5 | Ryu Swap, Ken Alternate | Chun-Li Alternate, Kazuya Alternate in file 2 | every costume loads in a battle; the menus' DLC gate does not reach the battle |

So Ember sends what the game's select sends: own = file 1 and no ids, second = file 2 and no ids, a custom slot = file 1
and its ten ids.

### E. The automatic pass, first run (2026-12-03 19:30)

R1 settled: `OnMenu(8, -1, -1); OnMenu(3, 14, 10)` from the main menu enters the mode (`MainMenu Transit CustomizeChara`,
`CustomizeChara Launch Init`), no black screen. The select took the confirm and handed the editor Ember's fighter
(`CustomizeCharaSelect Transit Menu`), the manager's call showed each costume, Back returned to the select
(`CustomizeCharaMenu Transit CharaSelect`, the commit with no change). 49 pictures in the first 2 minutes before the run
was stopped (the developer launch's `versus` arrived while the pass held the game: since then an armed launch makes the
pass step aside). About 7.5 s a fighter of three costumes; 44-102 ms to read, crop, shrink and write one picture.

### E. The automatic pass, from an empty cache (2026-12-03 20:05, 1280x720)

155 pictures (50 fighters x 3 costumes, 5 guests x 1), none given up, **371 s** from the main menu (about 7.5 s a fighter
of three costumes: the entry, the select's confirm and the editor's load, then each costume's load and 100 settling
frames). 21 MB on disk (256x320 PNG, filter Sub, about 135 KB each). A second start reads the stamp and the folder: "0 of
155 costume pictures to take". The contact sheet (`2-pass-contact-sheet-155.png`), every picture looked at: the right
fighter and costume in each, head and feet inside the frame with the same box for the tallest (Hugo, Jack-X, Kuma's
Alternate) and the smallest (Kuro, Toro), no part pulsing, no button guide; Ryu's costume 1 in its own colours although
the save's Custom 1 had been edited (the previews are zeroed, the decided colours untouched).

### D. The editor journey (2026-12-03 19:55-20:05)

- From the picker in a private room (seated, not Ready; `3-journey-in-room-picker-editor-back.png`): the team page's
  Colours row to Custom 1 shows its chips (one palette chip, nine own); Customize colours hid the shell and opened the
  editor on Ryu, Original, Custom 1; in-process presses changed the skin and Back left: `the editor saved RYU costume 1
  custom 1: 1.0.0.0.0.0.0.0.0.0`, `CustomizeCharaMenu Transit CharaSelect`, `CustomizeCharaSelect Transit Terminal`,
  `CustomizeChara Transit Back`, the shell back on the team page on the same row, "Colours saved: Original, Custom 1",
  the first chip now the costume's second colour.
- A Tekken fighter in another costume and slot (Kazuya, Swap, Custom 2, `SFXT_DEV_EDIT`): first by the manager's call,
  which showed Swap's model under the windows' "Original, Custom 1" and took no press after (fixed: the editor's own
  pages, ce3a6df9); then the editor opened on "Swap, Custom 2", the visit returned to the main menu.
- A console guest (Mega Man, Custom 1): saved `2.0.0.0.0.0.0.0.0.0`, back to the main menu.
- The battle draws a saved slot as the editor showed it (`4-saved-slot-editor-vs-battle.png`: Ryu's Custom 1 with the
  dark skin in the editor, on the VS screen and in the intro of a developer launch with that slot's ten ids).

### B, D. Two copies in a private room (2026-12-03 20:35, `room-run.sh`, `SFXT_DEV_ROOM`, no global input)

Rollback core path (`RoomBattle`, A3; the old netcode is gone from this branch since the merge of `ember/integration`
5759422e). Copy B (guest) seated, not Ready, went to the editor for its point (Ken, Original, Custom 1:
`SFXT_DEV_EDIT=point`), changed the skin by in-process presses and left: `the editor saved KEN costume 1 custom 1:
24.0.0.0.0.0.0.0.0.0`; meanwhile copy A (host) readied and its own visit was refused: `the editor for RYU costume 1
custom 1: you are Ready: take it back to change your colours`. Both Ready, one match: both copies filled the same
request (`RYU/KEN vs KEN/CNL`, seed 6c9eb5e2), both VS screens show B's purple-skinned Ken (and A's Ryu in its Custom 1,
the skin's second colour, close to its own) beside Chun-Li in Swap, and `sfxt-setting-diff.py`: **24 pointer dwords,
0 value differences** (the chara infos' blocks included). Copy A's pass ran while it waited and stepped aside at its
Ready (`the editor left PAU with no change`, then the battle). Grabs: `5-room-two-copies-editor-vs-battle.png`.

A first attempt asked for A's visit 25 s after both were seated: A was not Ready yet, the visit opened, the run sent A
no presses and A sat in the editor; A's parked Ready then expired ("The room did not finish the previous match in
time"), as the room's rules say for a seat that is not at its main menu. `SFXT_DEV_EDIT=point,ready` replaced it.

### D. An Alternate costume's colours (2026-12-04, `ember/ranks`, two copies in a private room, no global input)

Costume flags widened (`CostumeLicences`): every boot logs `sidecar: costumes: every costume in the data offered (50
fighters widened)` at each fill (the five guests have one costume). Copy B (guest, player2) picked Ken in Alternate with
Custom 1, sat, and opened the editor from its seat (`SFXT_DEV_EDIT=point`, held from Ready 90 s): the editor's own
costume pages reached Alternate (`the editor is the player's on KEN costume 3 custom 1`; before the change the pages
never offered it and the visit opened on Original), in-process presses changed the skin and Back saved it (`the editor
saved KEN costume 3 custom 1: 8.0.0.0.0.0.0.0.0.0`). Both Ready: copy A (host, player1) drew B's Ken in the Alternate
suit with the red skin on its VS screen, from the seat payload alone. The editor marks Alternate with the shop's cart,
as it marks the colours it would sell (a picture only: `DLC::CharaCostumePurchasableFlags`, not changed). Grabs in the
workspace's `notes\sfxt\ranks\`: `alt720b-editor.png`, `alt720b-edited.png`, `alt720b-vs-a.png`, `altc-40-a.png` (the round, on copy A).

### F. The picker (2026-12-03, 1280x720 and 1600x900)

`6-picker-beside-sf4-sfv.png`: SF4 Ember's costume gallery, SFV Ember's pick page and SFxT's team page side by side;
`7-team-page-1600x900.png`, `8-team-page-1280x720-custom-chips.png`. The look pane follows SFV's (the picture on top,
the words under it) with SF4's figure cards' fit (standing on its foot). The board's team pane names the costume and the
colours ("Original / Own colours"); the room's seat caption names the costume alone ("Ryu & Ken · Original").

## 10. Open product questions (recommended default first)

1. **Alternate costumes in the editor.** Settled 2026-12-04 (the maintainer: everything stays unlocked): every costume
   the data has is authorized in memory at the flags' fill (section 2, `CostumeLicences`), so an Alternate costume's
   custom slots are edited as any other's.
2. **The pictures' background.** Settled 2026-12-04: cut out (section 6.2), the wall as the fallback.
3. **A custom colour's picture.** Settled 2026-12-05 (Kate: "costume preview save function for custom outfits and
   colors"): taken as the player leaves the editor (section 5.1), the chips kept under it.
4. **The help pages.** Ember marks the first-visit help as seen before it enters the mode (in memory; the save keeps it
   only when the game writes the save). Default: as built.

### E. The framing rule (2026-12-04 01:30-02:10, rule versions 1 to 3)

From an empty cache: 155 looks in 380 s, the backdrop from 39 grabs (7,146 of 214,920 pixels unknown, the name tag's
letters), 64 MB with the sources. Rule 1 (rows with two pixels, no floor line) took the name tag and the floor's specks
into the box: every box ran from the tag to the grab's foot (15 logged at the edge), the figures shrank. Rule 2 (the
floor line, joined parts) and rule 3 (the window inside the grab) were recropped from the kept sources on a restart:
**155 pictures in 6.4 s**, nothing logged at an edge, no box doubted. Sheets: `9-pass-contact-sheet-155-fitted.png`
(sheet 2's order and labels), `10-worst-dozen-before-after.png`, `12-team-page-hugo-toro-1280x720.png`. Looked at every
picture: standing figures fill the room between the head and foot margins with their feet on one line; Hugo, Kuma's
teddy, Jack-X, Rufus, Zangief, Blanka and Ogre whole; Kuro, Toro, Pac-Man and Mega Man larger but still small. The name
tag shows behind small figures (it is the editor's own background).

### The cut-out question (for the maintainer; not built)

`11-cutout-samples.png`: Ryu, Hugo and Poison, the walled picture, the grab, the mask with its holes filled, and the
cut-out on a flat ground. The difference mask alone has holes wherever the figure's colour is within 24 of the wall
(browns, greys, shaded cloth) and where shading darkens evenly (the shadow test), so a cut-out needs the silhouette
filled (done for the sample: a close of 7 pixels and a flood from the border). With that: clean silhouettes for opaque
hair, weapons and props (Poison's whip); a dark fringe of 1 to 3 pixels of wall around the edge; the floor contact of
crouched feet partly lost (Hugo); floor shadows gone; the name tag's letters must be dropped (the joined-parts rule
does it). Not tested: glowing or transparent effects (Yoshimitsu's sword, Jack's lights), which add to the wall and would
cut out with a wall-coloured glow.

### The two-backdrop cut-out experiment (2026-12-04, not in the tree)

Asked: clean cut-outs with no model, by drawing the same pose over black and over white and solving alpha =
1 - (white - black) per pixel (colour premultiplied = black). Done for Ryu, Hugo and Yoshimitsu
(`13-two-backdrop-cutouts.png`; the code is `notes\sfxt\costumes	wo-backdrop-probe.patch`, with `two.sh` and
`two_sheet.py`: a developer probe on `SFXT_GRAB`, not kept in the tree).

- **The editor's frame** (one frame's draw stream logged through detours of the device's Clear, SetRenderTarget and
  Draw* calls): the scene goes to an offscreen 1280x720 target (with a second target bound beside it), cleared to 0;
  draws 1 to 4 are its backdrop (an untextured quad, the wall's 1024x1024 texture, a 256x256 one, a 256x128 multiply
  quad), all with depth off; then the model, about 24 indexed draws with depth on; then the post-processing (a
  1280-640-320-160-80 downsample chain, a blur, and the composite onto the back buffer, 1:1); then the UI (GFx: the
  panels, the button guide) on the back buffer. The backdrop is four identifiable draws, no RE of the scene needed.
- **The same pose twice**: in one frame, the backdrop's draws are skipped and every model draw is drawn twice, into the
  scene target (black) and into a target of Ember's cleared white with a depth buffer of its own; both are read as the
  scene target is left for the post-processing. Nothing of the game's clock moves between the two: they are one frame's
  draws. (A detail that cost a run: SetRenderTarget resets the viewport, which the game had set to the model's view; it
  must be put back after each switch.)
- **Result**: exact silhouettes (hair, Poison's whip in the earlier sample, Yoshimitsu's sword), no fringe, no holes, no
  floor shadow (the multiply quad drawn twice leaves none visible), alpha 0 or 1 at the edges (no multisampling: the
  edge is aliased at the grab's size and smooth once shrunk).
- **What does not come for free**:
  - the post-processing: the grab is taken before it, so there is no bloom (Yoshimitsu's sword keeps its green blade
    but loses its halo) and no tone curve (skin a little brighter and warmer than the walled picture). The two-colour
    maths cannot go through bloom (it spreads across the edge) or a non-linear tone map; the product should grab before
    them and, if wanted, apply a fixed tone curve to the cut-out;
  - the name tag is drawn inside the scene with depth on, among the model's draws: it comes out as part of the cut-out
    (Hugo's hair touches it); the largest-part rule drops it where it stands apart; its own draw is still to be found
    (its texture or its place in the order) so it can be skipped outright;
  - multisampling (off in this config): with MSAA on, Ember's white target must be multisampled like the scene's and
    both resolved before the solve (not tried); DXVK only (no Windows run).
- **Cost**: two readbacks of the 1280x720 scene in the same frame (about 20 ms each) and a per-pixel solve: about 6 s
  more for the 155 looks; no second frame, no extra settling.
- **The fit rule** can take its box from the alpha directly (exact: the largest part above a small alpha), with no
  backdrop model and no shadow test.

### F. The cut-out (2026-12-04, laptop under Proton/DXVK and the desktop's native Direct3D 9)

- **Run 1** (from an empty cache, `SFXT_TWO_PROBE`, a temporary probe that logged the grabbed frame's draws and drew
  each alone): 155 of 155 cut out, 393 s. The probe showed the name tag is backdrop draw 3 (a 256x256 texture, depth
  off), the same four backdrop draws in every look, and no depth-off draw after the figure's first. It also showed the
  finished frame's black is (18, 12, 20), and Hugo cut by the panels' edge: the lift and `kCutOutBox` came of it.
- **Run 2** (the lift, the wide box): 155 of 155 cut out, the pass 389 s (a build was running beside it), 75 to 186 ms a
  look, mean 104 ms; nothing at the grab's left or right edge. Recropped by rule 5 (clear outside) from the kept sources.
- **The review** (sheets `17-cutouts-155-pane.png`, `18-cutouts-155-checker.png` in sheet 16's order; the twelve hard
  ones large and `19-cutout-edges-vs-model.png` at 4x beside the bake-off's model D): every picture looked at. No name
  tag, no wall, no fringe on the pane or on white; edges soft over one or two pixels; props whole (Poison's whip,
  Yoshimitsu's sword, Vega's claw, Ogre's hair); holes only where the figure has a gap (between arms and body, between
  legs). Silhouette against the model's (another frame of the idle pose): IoU median 0.977, lowest 0.916. Colour against
  the walled grab of the same look (another frame; the interior eroded 4 pixels): mean difference 5.2 levels of 255 per
  channel (median over the roster), worst 11.5 (Kuma's Swap fur), the cut-out 2 to 3 levels darker (the wall's own bloom
  is no longer added to the figure). Not right, and why: the editor's camera cuts the foot of the biggest figures, as in
  the walled pictures (Kuma 1 to 3 at the seat, Pac-Man's log; a few rows of the soles of Blanka 1 and 2, Bob, Bryan,
  Cole, Akuma, Heihachi, Ibuki 2, King, Mega Man, Rufus): they end in a straight line on the baseline. Glows read as
  light on the pane and vanish on white, as added light does.
- **Windows** (`laptop-setup\windows\sfxt-costume-pass.ps1`, the desktop's copy windowed, no input; it drew at
  1024x768, a 4:3 frame): 155 of 155 cut out with 4x, the pass 635 s with two lab copies running beside it, 172 ms a
  look. Its cut-outs agree with Proton's: interior colour means within 0.5 level (Ryu, Hugo), residual against its own
  walled grabs 6.5 (Proton 5.2), `21-windows-vs-proton.png`.
- **The picker** (`20-team-page-cutout-1280x720.png`, `-1600x900.png`): Hugo with Custom 1's chips, Toro, Yoshimitsu,
  Mega Man on the pane. A soft contact shadow was tried as a mock on the 1600x900 shots (right of that sheet): on the
  dark pane it is barely visible and the figures do not look pasted on without it, so none is drawn.
- **Windows, again** (the final build, the kept looks recropped by rule 5 in 42 s): the same pictures. One of two starts
  logged the game thread stuck in the frame limiter at the main menu for minutes before the pass could start (`hang:`
  lines; the other start had one 5 s stall and went on): before any costume code runs, left with the integration line.

### G. The picture of the player's colours (2026-12-05, laptop under Proton, lab build, one copy)

`sfxt-costume-run.sh`: SFXT_DEV_EDIT opens the editor on the pick's point (Ryu, Original, Custom 1); in-process presses
open Skin's palette, move a row down and choose, then the editor's Back.

- **c1** (the editor's Back given the select's way into the editor): `CustomizeCharaMenu Transit CharaSelect`, then
  `CustomizeChara Transit Back`: the mode ended, no picture. The second entry replaced it.
- **c2**: the presses landed on Normal 1 (the colours saved 0.0.0.0.0.0.0.0.0.0, the costume's own): no picture asked,
  as it should be.
- **c3**: the editor saved 4.0.0.0.0.0.0.0.0.0; the main menu took input 1.2 s after the Back, Ember entered the mode
  again (`MainMenuBackToCustomize Transit CustomizeChara`, straight into the editor on Ryu), the editor left with no
  change, and `RYU-1-c1-04000000000000000000.png` was taken (cut out, 28 ms in the game's frames, 78 ms written):
  4.6 s from the player's Back to the main menu again, the shell shown after. The picture is the red-skinned Ryu
  (the workspace's `notes\sfxt\costumes\custom-picture-2026-12-05`). A stray Back of the script's at the second entry's
  start did not stop it.
