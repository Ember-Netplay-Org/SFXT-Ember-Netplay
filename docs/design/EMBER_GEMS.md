# SFxT Ember: gems

SFxT's gems in Ember's picker and in every room match and Training launch: which sets a fighter may carry, how a player
builds their own, how the ids reach the other machine and the game, and the one change to the shared library.

## 1. What a player sees

- **Gems row**, one per fighter on the team page. Left and Right step the sets the table's rule allows; Select ("Choose")
  opens the Gems page on that fighter's row. The detail says the table's rule in a sentence (`savegems::RuleLine`).
- **Gems page** (`SfxtGemChoice`, screen `gem-choice`), opened by the Gems row and straight from the room bar's Gems button
  (`SelectionStart::Options`). Two rows of cards, the point's over the partner's (Up and Down between them, Left and Right
  along one): No gems, the five tournament sets, Capcom set 1 and 2 where the fighter has them, each own set that is not
  empty ("My set 2 · Rushdown"), then "+ New set" while an own set is free. Each card shows its gems' category icons and
  its name; the set the room match takes is marked "In use". A row shows as many cards as fit, the page of them that holds
  the focus. The pane shows the focused set's gems in the game's words.
  - Select on a card the table takes equips it (`SetPick`) and goes back: to the room when the page was opened from the
    room bar, to the team page otherwise. A card the rule does not take stays, dimmed, with why ("Casual tables only:
    this table plays the tournament sets."); Select on it says so and equips nothing.
  - Y (hint "Edit" or "Copy to my sets"): an own set opens in the editor; a tournament or Capcom set is copied, with its
    name, into the first free own set, which opens; "+ New set" (Select or Y) opens the first free set.
  - **Copy sets from game save**, under the rows, asks first (a confirmation): one stray press must not copy hundreds of
    sets.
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

Ember's own pages, not the game's Gem Customize: the game's menus are not needed, and the sets live with the pick. The
editor is always on one own set of one fighter, opened from the Gems page.

- **Set page**, titled "Ryu · My set 2 · Rushdown": Name (keyboard), Gem 1-3 (Select: the list for that place), "Clear
  this set" (a confirmation). The pane shows the set's pips and every gem in the game's words. Each change is stored at
  once (`SetGemSet`).
- **List page**: Empty first, then the gems under tabs of the game's categories (All, Attack, Defense, Speed, Vitality,
  Cross Gauge, Assist; LB and RB), each category tab led by its icon (`GameMenu::tabPictures`). Each row is the gem's name and what sets it off; where two gems share both, the row adds
  what it does, for how long and its cost until the two read apart. A gem the set cannot take is disabled with why
  ("Needs 3 slots; 1 free.", "This set has it twice already."). The pane shows the focused gem in full and the set with it.
  A gem chosen goes in and the set page comes back on the next empty place (the same place for Empty or a full set).
- A set is kept packed, as the game keeps a unit: emptying a place moves the later gems up, and a filled place's detail
  says so.
- **Back from the editor** equips the set on its fighter where the table takes it ("Ryu carries My set 2 · Rushdown.");
  where it does not, the line says it was saved and that only Casual tables play own sets. A set left empty is carried by
  nobody.
- **Copy sets from game save** (`savegems::CopyFromGameSave`, on the Gems page): each unit the loaded save holds that the
  game's rules allow, with its name, copied into the same-numbered set where that set is empty. Never replaces a set the
  player built.
- Pictures are the game's own: `CMN/ui/common/gem_icon/gem_icon.emz` (category icons, slot, clock, up and down arrows,
  32x32, drawn at 32 beside a gem's name and on the cards, 22 beside a line) and the HUD's pips in
  `CMN/ui/battle/hud/cockpit_bottom.emz` (`gem_cmn.dds`, 17x13 each, drawn half again as large). A seat's gem icons on
  the room's table card are up to 22 px, smaller only where the fighter's picture is too small for them.
- Words are the game's own, read from the player's game folder (`SfxtGameText`, `SfxtGemText`: `gem.m4s`,
  `gem_info.m4s`, `gem_menu.m4s`). No game text is copied into Ember; a gem whose words are missing shows its number.

## 3. Data and wire

- The gem table and Capcom's presets come from the community `SFTK.exe` (`tools/gems/extract_gems.py` writes
  `src/ember/SfxtGemData.inc`, the one checked-in copy, which the game and the room host compile; `--check` with the
  game folder proves it matches the exe, and the tool's tests check its fingerprint and row counts). The game's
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
- Icons on the editor's rows would need an icon field on the library's `MenuEntry`; today they show in the panes, on the
  Gems page's cards and on the list's tabs.
