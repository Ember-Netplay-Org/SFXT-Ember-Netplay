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
  game-facing name (`FighterAt(id)->code`). Those 55 are the built-in roster; a
  game whose const.lua lists more fighters after them gets them as custom
  fighters at const.lua's ids, read at the game's start
  (`EMBER_CUSTOM_FIGHTERS.md`).
- **Costumes**: `costume_num` per fighter, 3 for the 50 regular fighters, 1 for
  the five guests. `Match.cxx` ForceMatch forces a guest's costume to 1.
- **Stage id = index in `fields`** (0 = TRN Training Stage ... 10 = PDB
  Pandora's Box; 11 entries). The game names a stage by code and floor
  (`SFXT_FORCE_STAGE="ELV/0"`, `Match.cxx` header and `StageLookupHook`;
  `fields` has `floor_count` 1 to 3). A stage choice in a room is
  `stage * 4 + slot` (`roster::StageChoice(stage, Floors)`): slot 0..2 a fixed floor (from 0, as in `ELV/0`; only on a
  stage with more than one floor), slot 3 All floors (start on floor 0, the floor-change gate set). The launch writes the
  Setting's stage group as the game's own Versus stage select does (S 0x9A8A70): {descriptor, floor, 0, gate}.
- Gems and voice ride with the pick: the seat's payload carries the units' ids (`gems::Pack`) and both fighters' voices,
  and the game's own writer (`fill::WriteFighters`) puts them into the chara info (+0x50 gems, +0x18 voice). The old
  FRaccie forced match (`Match.cxx` FillRequest) had left both 0.

## Colours: the game's own five choices (settled 2026-12-03; docs/design/EMBER_COSTUMES.md section 2)

The request's chara info (0xB0 bytes) has the colour file at +8 and, at +0x28, a customisation block of **ten 32-bit
palette ids, one per colour cluster of the costume** (`<CODE>_<costume>.color_cluster.lua`; the block is always ten).
Per cluster, id 0 draws colour file 1's colour of that cluster, id 1 file 2's, ids 2 to 63 the Customize palette's entry
id - 2 (the applier loads files 01 and 02 of every costume whatever the request's file). A pick's colour is one of the
five choices the game's own select offers, sent as that select sends it:

| Pick colour | Shown as | Colour file | Block |
|---|---|---|---|
| 0 | Own colours | 1 | ten 0 |
| 1 | Second colours | 2 | ten 0 |
| 2, 3, 4 | Custom 1, 2, 3 | 1 | the owner's save slot's ten ids, in the seat's payload |

Seen on the laptop (EMBER_COSTUMES.md 9, and the integrator's runs, commit 5759422e): file 1 honours the block (file 1
with ten 4 or ten 5 is the same one-colour look as file 2 with them); file 1 with ten 1 is exactly file 2 with ten 0
(the costume's second colours: Ryu's navy gi and yellow headband), so file 2 is not needed to draw any look, but the
game's select sends it for its colour 2 and Ember sends the same. What the earlier model got wrong: it read file 2's
look under an empty block as "an id of 0 made 1 (teal)" and took the 58 palette entries for whole-fighter colours to
paint through file 2; colours 3 to 6 drew white because they are not colour choices at all (the game's select never
sends them). The custom slot's ten ids (20 bytes for a team) ride in the seat's payload (`SfxtPick` `SeatTeam`,
`ToPayload`, `ValidSeat`).

Costumes 1 to 3 are Original, Swap and Alternate (the exe's names); the menus offer Swap and Alternate only under a
DLC licence (Swap is granted by the community pack's licences, Alternate is not), the battle loads all three.

## Rule: no fighter twice on one team

Source: `docs/design/online/BUILD_PLAN.md` I12 ("a 2v2 side never has one
fighter twice", written for the room's seat picks) and the shipped game's
behaviour as played (a team of one character twice is not offered).
**Not verified in the exe or the data**: nothing in const.lua states it. Opposing sides may
mirror each other (not restricted here).

## Not verified

1. **Colour files 3 to 6** (`<CODE>_<costume>_03..06.obj.emm`) are in the data but no menu sends them; Ember does not
   either. Palette ids above 63 are refused (the save's own bound).
2. **Gems.** The game's gem model (`GemControlComponent`, the Request's gem
   fields) is not mapped; the codec accepts only 0. Raising it means defining the
   gem set's size and a codec rule, then `ValidTeam`.
3. **Stages in Versus.** Every stage is offered, the Training Stage included; its
   board lists ANT, PDB and TRN. Random leaves the Training Stage out.
4. **Stage floors** are taken as 0-based from `ELV/0` only; the number of
   selectable floors per stage is `floor_count`, which is not verified against
   the stage-select screen. The select's rule for the gate is read from its code (S 0x9A8A70): no floor chosen gives
   {stage, 0, 0, 1}, a chosen floor n gives {stage, n, 0, 0}.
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
