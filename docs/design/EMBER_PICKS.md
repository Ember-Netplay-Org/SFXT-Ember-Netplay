# Ember picks for SFxT

How a player's team (two fighters, each with a costume and a colour, plus gems)
travels in Ember's one fixed pick record, which ids the game uses, and what is
not yet verified. Code: `src/ember/SfxtPick.*` (the only codec),
`src/ember/SfxtRoster.*` (roster and stages). Data: `data/pick-space.json`,
`src/ember/SfxtRosterData.inc`. Tests: `tests/ember/SfxtPickTests.cxx`.

## The mapping

| `selection::Pick` field | SFxT meaning |
|---|---|
| `fighter`, `costume`, `color` | point fighter id, costume, colour |
| `ultra` | partner fighter id |
| `personalAction`, `winQuote` | partner costume, partner colour |
| `handicap` | gem set (0 = off; the only value accepted for now) |
| `edition` | always 14 (the library default; SFxT has none) |
| `size` | always 0 |

Costumes and colours count from 0 in the pick. The game numbers costumes and colour
files from 1 (`Match.cxx` FillRequest, and 0 means "keep the menu's"), so the code that
fills the game's request adds 1; a colour is a file and a paint (section "Colours"). The library catalog wants costumes numbered from 0
(`GameCatalog::costumeCount`) and a default pick of all zeros, which is why the
pick is zero-based.

A pick is valid when edition is 14, size is 0, gems are off, both fighters
exist, each costume and colour is in range, and the two fighters differ.
`FitPick` makes any pick valid (unknown fighter becomes the first, bad costume
or colour the first, a partner equal to the point the next fighter).

## Id semantics and evidence

- **Fighter id = index in `charas` of `patch/CMN/boot/game/const.lua`** (0 = RYU
  ... 49 = LEI, then the guests 50 MGM, 51 PCM, 52 WHC, 53 CMG, 54 BLC). 55
  entries, all of them playable (`unlock = 'default'`, `package = 'STD'`).
  The game itself names a fighter by its three-letter code, not an index:
  `Match.cxx` `ForceMatch` takes `RYU/1/1` and `FillRequest` calls
  `g_charaCode(info, GameString(p.code))`; guests are recognised by
  `guests::IsGuest(code)` (`Match.cxx` ForceMatch). The index is therefore
  Ember's own id, stable only for one const.lua; the data fingerprint
  (sha256 of const.lua, `Fingerprint()`) is the guard, and the code is the
  game-facing name (`FighterAt(id)->code`).
- **Costumes**: `costume_num` per fighter, 3 for the 50 regular fighters, 1 for
  the five guests. `Match.cxx` ForceMatch forces a guest's costume to 1.
- **Stage id = index in `fields`** (0 = TRN Training Stage ... 10 = PDB
  Pandora's Box; 11 entries). The game names a stage by code and floor
  (`SFXT_FORCE_STAGE="ELV/0"`, `Match.cxx` header and `StageLookupHook`;
  `fields` has `floor_count` 1 to 3). A stage choice in a room is
  `stage * 4 + floor` (`StageChoice`), floors from 0 as in `ELV/0`.
- Gems and voice are filled by the game's own fallback in forced matches
  (`Match.cxx` FillRequest: "no gems, voice 0").

## Colours: what the game draws (verified 2026-12-03, laptop, Rolento costume 3)

The request's chara info (0xB0 bytes) has the colour at +8 and, at +0x28, a customisation block of **ten 32-bit
palette ids (40 bytes), one per cluster of the costume**: `<CODE>_<costume>.color_cluster.lua` lists the clusters
(Rolento: SKIN1, SKIN2, HAIR, CLOTH1, CLOTH2, PARTS1 to PARTS5); 127 of the 158 costume files list ten, the others 1 to 9, and
the block is always ten ids (the rest are not read). The loader
(IDA, exe `sub_8CB200` for a chara info, `sub_B0D440` for the block, `sub_B0C340` for the file) reads `<CODE>/<CODE>_<costume
2 digits>_<colour 2 digits>.obj.emm`; the data has the colours 1 to 6 for every costume of the 50 regular fighters and the
guests (checked by `extract_roster.py`).

| Request colour | What the game draws (seen) |
|---|---|
| 1 | the costume's own colours (orange overalls for Rolento's costume 3) |
| 2 | the custom colour: the ten block ids paint the clusters; an id of 0 is made 1 (teal), ids 2 to 64 draw as the palette says (2 black, 3 silver, 4 red, 5 blue, 8 red, 10 green, 12 and 36 console colours, 59 to 64 shaded or bright) |
| 3 to 6 | custom slots: **all white** with an empty block (this was the defect: the old model sent colours 1 to 59 as the colour field, so most picks were files 3 to 6, or a file that does not exist) |
| 7 and above | no file: the game stops with "Failed to load game" (seen for 7, 12 and 59) |

So the DLC colour ids 4 to 59 are palette entries, not whole-fighter colours. A pick's colour index is therefore: 0 =
colour 1 (own colours), 1 to 58 = colour 2 with the block set to palette id `index + 1` on all ten clusters
(`roster::ColourFileOf`, `PaintOf`; `LaunchFighter::paint`). Nothing depends on the local save. Real custom colours
(a different id per cluster) would have to travel with the pick: ten ids of one byte each (10 bytes) per fighter, 20
for a team.

### Seen 2026-12-03 evening: file 1 honours the block too (single-copy developer launches)

Community v1.2 under Proton, `SFXT_FORCE_PICKS` with the fourth number written on all ten clusters of every fighter
(`game/VersusLaunch` writes the block whatever the file), Urban War Zone, a grab 25 s into the round. Shots:
`notes\sfxt
etplay-shots\colour-test\`.

| Request | What the game draws (Ryu, Guile, Chun-Li points) |
|---|---|
| file 1, block all 5 (`col-file1-pal5`) | every cluster blue: **file 1 paints from the block as well** |
| file 2, block all 5 (`col-file2-pal5`) | every cluster blue, the same look as file 1 with the block |
| file 1, block all 1 (`col-file1-pal1`) | a second built-in look, not the own colours: Ryu in a dark navy gi with red gloves, Guile in white and sand |
| costume 2, file 1, empty block (`cos-2`) | the Swap costumes: Ryu in a green and red armour, Chun-Li as the panda |
| costume 3, file 1, empty block (`cos-3`) | a third look: Ryu sleeveless in brown with red gloves and wraps, Chun-Li in a white qipao |

So the game's own model (file 1 + the block, id 0 = the costume's own colours, id 1 = "Normal 2") matches what is seen;
the table above this section (file 1 = own colours) held only because the block was empty. Costume 1 is the default,
2 the Swap costume, 3 a third costume (the alternate pack) for Ryu and Chun-Li; the editor offering only "Original" and
"Swap" was not looked into. Only recorded here: the costume engineer (`ember/costume-previews`) settles the model.

## Rule: no fighter twice on one team

Source: `docs/design/online/BUILD_PLAN.md` I12 ("a 2v2 side never has one
fighter twice", written for the room's seat picks) and the shipped game's
behaviour as played (a team of one character twice is not offered).
**Not verified in the exe or the data**: nothing in const.lua states it. Opposing sides may
mirror each other (not restricted here).

## Not verified

1. **Colours of the other costumes' presets.** The game's colour files 3 to 6 (`<CODE>_<costume>_03..06.obj.emm`)
   are not offered: a request that names one without a customisation block is drawn all white, and where their block
   comes from (the player's save, most likely) is not read. Palette ids 60 to 65 draw (id 60 and 64 seen) but are in
   no colour table, so they are not offered. What `ConsoleColours.cxx` fills is Community-build only; Ember has no
   other build.
2. **Gems.** The game's gem model (`GemControlComponent`, the Request's gem
   fields) is not mapped; the codec accepts only 0. Raising it means defining the
   gem set's size and a codec rule, then `ValidTeam`.
3. **Stages in Versus.** `versus` is true for every stage except TRN. Whether
   the two boss stages (ANT, PDB) are offered in Versus is not verified.
4. **Stage floors** are taken as 0-based from `ELV/0` only; the number of
   selectable floors per stage is `floor_count`, which is not verified against
   the stage-select screen.
5. **Roster order** on the game's select screen is not read; id order is
   const.lua order, not the screen's.
6. English names are Ember's own table in the tool (the game's `name` fields are
   not read); "GKI" is shown as Akuma.

## Regenerate

```
python -I tools/roster/test_extract_roster.py
python -I tools/roster/extract_roster.py "<game folder>"          # writes both files
python -I tools/roster/extract_roster.py "<game folder>" --check  # fails when they differ
```

`<game folder>` is the folder holding `patch/CMN/boot/game/const.lua`. The tool
fails with the line it could not read, a missing English name, a repeated code,
or a costume count outside 1 to 3. Output is deterministic; commit both files
together with the const.lua change that caused them.
