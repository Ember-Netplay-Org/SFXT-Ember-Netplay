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

Costumes and colours count from 0 in the pick. The game numbers both from 1
(`Match.cxx` FillRequest: `field[1] = p.costume ? p.costume : 1`, same for the
colour, and 0 means "keep the menu's"), so the code that fills the game's
request adds 1. The library catalog wants costumes numbered from 0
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

## Rule: no fighter twice on one team

Source: `docs/design/online/BUILD_PLAN.md` I12 ("a 2v2 side never has one
fighter twice", written for the room's seat picks) and the shipped game's
behaviour as played (a team of one character twice is not offered).
**Not verified in the exe or the data**: nothing in const.lua states it. Opposing sides may
mirror each other (not restricted here).

## Not verified

1. **Colours.** const.lua holds no colour data. `kColours = 59` is the highest
   colour id in the DLC colour table (40 exe rows plus the 16 `ConsoleColours.cxx`
   adds, ids 4 to 59, `ADDRESSES.md` "COLOURS") plus the three free colours
   1 to 3, for every fighter and costume alike. Whether each costume, and each
   guest, offers all 59 is not verified; the pick space is one constant to
   correct.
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
