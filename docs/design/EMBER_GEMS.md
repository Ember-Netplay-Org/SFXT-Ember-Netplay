# SFxT Ember: gems

SFxT's gems in Ember's picker and in every room match and Training launch: which sets a fighter may carry, how a player
builds their own, how the ids reach the other machine and the game, and the one change to the shared library.

## 1. What a player sees

- **Gems row**, one per fighter on the team page. Left and Right step the sets the table's rule allows; Select opens the
  editor for that fighter's own sets. The detail says the table's rule in a sentence (`savegems::RuleLine`).
- **Choices** (`gems::Choice`, four bits per fighter in the pick):

  | Choice | What the fighter carries | Where the ids come from |
  |---|---|---|
  | No gems | nothing | - |
  | Attack, Defense, Cross Gauge, Pandora, Balance (Standard 1-5) | the five tournament sets: v2013's default units, which a new save gets and Evo 2013 allowed; the same for every fighter | `kStandardSets` |
  | Capcom set 1, 2 | Capcom's two preset units for that fighter | the exe's preset table (`kSampleUnits`) |
  | My set 1-5 | the player's own sets for that fighter | Ember's pick store (`GemSetsOf`) |

- **Table rule** (room host's option, `room::Rules::gameRule`): **Standard** (default: the tournament sets alone, as
  Evo 2013 played), **Casual** (any set: Capcom's presets and the player's own too) or **Off**. A pick the rule does not allow is sent as No gems
  (`savegems::FittedToRule`), so a seat never fails the table's check.

## 2. The editor (`SfxtGemPages`, `SfxtGemDraw`)

Ember's own pages, not the game's Gem Customize: the game's menus are not needed, and the sets live with the pick.

- **Sets page**: Set (Left/Right: My set 1-5), Name (keyboard), Gem 1-3 (Select: the list for that place), "Copy sets from
  game save", "Clear this set". The pane shows the set's pips and every gem in the game's words.
- **List page**: Empty, then all 265 gems grouped by the game's categories (Attack, Defense, Speed, Vitality, Cross
  Gauge, Assist), each row the gem's name and what sets it off. A gem the set cannot take is disabled with why ("Needs 3
  slots; 1 free.", "This set has it twice already."). The pane shows the focused gem in full and the set with it.
- A set is kept packed, as the game keeps a unit: emptying a place moves the later gems up.
- **Copy sets from game save** (`savegems::CopyFromGameSave`): each unit the loaded save holds that the game's rules
  allow, with its name, copied into the same-numbered set where that set is empty. Never replaces a set the player built.
- Pictures are the game's own: `CMN/ui/common/gem_icon/gem_icon.emz` (category icons, slot, clock, up and down arrows,
  32x32) and the HUD's pips in `CMN/ui/battle/hud/cockpit_bottom.emz` (`gem_cmn.dds`, 17x13 each).
- Words are the game's own, read from the player's game folder (`SfxtGameText`, `SfxtGemText`: `gem.m4s`,
  `gem_info.m4s`, `gem_menu.m4s`). No game text is copied into Ember; a gem whose words are missing shows its number.

## 3. Data and wire

- The gem table and Capcom's presets come from the community `SFTK.exe` (`tools/gems/extract_gems.py` writes
  `src/ember/SfxtGemData.inc` and `data/gems.json`; `--check` proves the checked-in copy matches the exe). The game's
  rules for a unit are `gems::Check` (cost, the same gem three times, three assists of one family).
- The pick carries each fighter's choice; the seat's payload carries both units as ids (12 bytes, `gems::Pack`), so
  every machine launches the same ids without anyone's save. `picks::ValidSeat` checks the payload under the table's
  rule at every boundary (member's send, the room's authority, each participant's entry).
- The launch writes each fighter's unit into chara info +0x50 (five u16 slots, 0xFFFF empty).

## 4. The shared library change, and why

**Reason:** the gem rule is a table rule the host chooses and every machine must agree on before a match, like the round
count. Only the room's rules travel that way, and they had no place for a rule a game defines. The change adds one
generic seam (a game-defined rule byte with names from the game's catalog), not SFxT logic: any game can use it, and
the gem meanings stay in SFxT's adapter (`gems::Rule`).

What changed (branch `sfxt/gems`):

- `room::Rules::gameRule` (one byte, `ValidGameRule`, 0 = the game's default) and `LobbyData::gameRule`.
- `GameCatalog::gameRule` (name, detail, choice names; null for SF4 and SFV) and `validSeatPayload` takes the rule.
- The host's options show the row only where the catalog has a rule (`RuleRows`, `RoomTableRows`); `AdjustRule` steps it.
- The wire and saved defaults write `game_rule` / `gameRule` only when it is not 0.

**SF4 and SFV unchanged:** their catalogs have no game rule, so no row shows, `gameRule` stays 0 and is never written:
their room JSON, saved defaults and lobby data are byte for byte as before, and a peer from before the change reads
them (missing key = 0). To prove before merging: the library's own tests, SF4's targeted room tests and a UiRender
comparison of the room options screen.

## 5. Owed

- Lab checks in the game: a save's units read back correctly; effects as the game shows them; the unit slot budget
  (`kMaxUnitCost` is the structural five, not yet measured) and three gems per unit.
- A two-copy room match with gems on both sides, presets and own sets, on an impaired link.
- The tournament sets come from the published list (EventHubs, 2013-02-04: list numbers Attack 001 019 038, Defense
  046 050 056, Cross Gauge 207 205 214, Pandora 024 245 139, Balance 001 048 205), mapped to ids by the table's list
  numbers; every name and level matches the table except the list's "024 Immense Power Lv. 3", which the table has as
  Lv. 1 (the only Immense Power gem set off by Pandora, as the set's other two are). Owed: the exe's new-save units
  (built in code, not a data table) or a new save read back in the lab, to confirm them.
- Icons on the rows themselves would need an icon field on the library's `MenuEntry`; today they show in the panes.
