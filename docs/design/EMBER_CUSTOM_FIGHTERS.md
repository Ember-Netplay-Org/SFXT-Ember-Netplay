# Custom fighters

Status: built 2026-12-26 on 1.0.1, unit-tested; **not run in the game** (see "Not verified"). A game whose `const.lua`
lists fighters after the 55 this build knows gets them in Ember's picker without a new build. Code:
`src/ember/SfxtRosterLua.*` (the reader), `src/ember/SfxtRoster.*` (`Adopt`), `src/sfxt/GameData.cxx` (`LoadRoster`,
the fingerprint), `src/sfxt/CustomFighterData.*` (the data hash). Tests: `tests/ember/SfxtRosterLuaTests.cxx`,
`tests/sidecar/custom_fighter_data_test.cxx`.

## What happens

1. **At the game's start** (`Sidecar.cxx` `DllMain`, after the patch overlay's hooks and the guests, before Ember's
   shell is installed) `LoadRoster` reads `patch\CMN\boot\game\const.lua` through the hooked file API: the file the
   game itself will read, the overlay's copy when one is served.
2. **The reader** (`roster::ListedFighters`) takes the top-level `charas` table: each entry's `code`, `name` and
   `costume_num`. It reads the same Lua `tools/roster/extract_roster.py` reads and stops with the line at anything
   else. Nothing after the table is read.
3. **The roster** (`roster::Adopt`) takes the list only when it **begins with the built-in roster**: the same codes in
   the same order with the same costume counts. The entries after it become fighters 55, 56, ... (`Fighter::custom`),
   each with a three-character code of A-Z and 0-9 that no other fighter has and 1 to 3 costumes. Any other list is
   refused whole and the built-in roster stays, as before this change. 255 fighters at most.
4. **One log line** says what was found: `sidecar: roster: 56 fighters, 1 of them custom: ALX (Alex)`,
   `sidecar: roster: the built-in 55 fighters`, or the reason a list was refused.

A custom fighter's name is `const.lua`'s `name` when it is 1 to 32 printable ASCII characters, else its code. The
built-in fighters keep Ember's own names (`const.lua` says "Gouki", "MEGA MAN").

## Why the list must begin with the built-in roster

A fighter's id is its place in `charas`: the game's own per-fighter tables go by it (`VoiceOptions.hxx`), a pick carries
it, and the public room host judges picks by the roster it was built with. Ids 0 to 54 therefore mean the same fighter
in every copy of a version, with custom fighters or without, and a custom fighter never takes a built-in fighter's id.
A `const.lua` that reorders, removes or recostumes a built-in fighter is another game's data: the data fingerprint
already keeps it out of rooms, and the roster does not follow it.

The roster must not grow after anything has counted it (the catalog, the pictures and the pick store keep what they
read): `Adopt` refuses once `FighterCount()` was called, with "the roster was read before the game's const.lua".

## Rooms: only identical data meets

- **Roster fingerprint.** Unchanged, the built-in roster's, with custom fighters too. What guards the ids from 55 up is
  the data fingerprint, which the build id carries beside it and which is read before any room is entered.
- **Data fingerprint.** It already holds the bytes of the `const.lua` the game reads (a gameplay file of the patch
  manifest; `const.lua=<hash>` without a manifest), by FNV-1a: it tells honest copies apart, it is not a proof. The
  manifest lists the built-in fighters' files only, so `LogGameData` adds
  `;custom=<hash>` in a game with custom fighters (`customdata::Hash`): for each custom fighter, every file under
  `<patch|resource|stream>\CMN\battle\chara\<CODE>\` and `<patch|resource|stream>\CMN\battle\regulation\<any>\<CODE>\`
  by path and size, and `.bac`, `.bcm` and `.acb` files by their bytes (the classes the patch calls gameplay). A game
  without custom fighters has no `custom=` part: its build id is what it was. A file that could not be read is named
  in the log (`game data: custom fighter data could not be read: ...`).
- It is hashed into the build id (`ReadBuildId`), so a copy with custom fighters meets only copies with the same
  `const.lua` and the same custom fighter files, **in every room, not only when a custom fighter is picked**.

## The patch overlay

`const.lua` is a gameplay file of the Ember SFxT Patch. Nothing in the patch changed:

- A Complete PC Fix v1.2 copy with a modified `const.lua` and no `--patch-reference` folder: the launcher cannot build
  the target file, the game reads its own `const.lua`, the custom fighters appear, and the copy is "Different game
  data" to stock copies (as it already was before this change).
- With a reference folder (or any source the target can be rebuilt from) the overlay serves the target `const.lua`:
  the game and Ember both read the stock roster, and the copy plays with everyone.

Whether Ember should offer that choice to the player is open (below).

## Not verified

1. **The game with a 56th fighter.** No custom fighter was run. The exe has fixed tables of 55 codes (the online index,
   `GuestSites.hxx` F1) and picks each fighter's component classes by code (`Guests.hxx` F5); the five guests needed exe
   changes to be playable. Whether offline Versus loads a new code without one is not known. Needs a real custom
   fighter's data, then a lab run (two copies, every checkpoint equal).
2. **The full build and ctest.** The new sources compile clean with MSVC 19.51 (`/W4 /WX /permissive-`, C++20) and
   `SfxtPick` (36 test cases, the new ones included) and `SfxtCustomFighterData` pass, built standalone against the
   public `sfxt/lib` headers; `GameData.cxx` passes a syntax check. The product build was not run: the library tag
   `sfxt-lib-1.0.1` is not on the public library repository.
3. **The reader against the game's Lua.** It read the v1.2 `const.lua` (sha256 `9afa2c71...`) as the 55 built-in
   fighters, and a copy with one entry added as 56. A `const.lua` written in Lua the reader does not take (arithmetic,
   calls, `charas` built by code) gives the built-in roster and a log line.
4. **The shell with a fighter it has no data for.** A custom fighter has no gem presets (`gems::PresetUnit` is by code:
   the Standard sets and own sets work), no cut-out pictures in `assets/looks`, and a face only when its
   `sel_<CODE>` picture is in the game's files. Read from the code, not seen.

## Known limit: saved looks and gem sets

The pick store keeps looks and own gem sets by fighter code and skips a code the roster lacks
(`SfxtPickStore.cxx` `GemSetsFrom`, `LooksFrom`), then writes its whole section back at the next change. A start with
the built-in roster only (the overlay serving the stock `const.lua`, or a `const.lua` that was refused) followed by
any pick or gem set change therefore drops what was saved for the custom fighters, and a custom point or partner pick
becomes a built-in one. Not fixed here: the store should keep entries of codes it does not know and write them back.

## Open decisions

1. **Public rooms.** The room host is built with the built-in roster and serves every data hash of its version
   (`PUBLIC_ROOMS.md`), so it refuses a pick of fighter 55 or above. Custom fighters work in private rooms only until
   the host is told a room's roster (the build id does not carry it).
2. **The overlay and a modified `const.lua`.** Today the outcome depends on whether the launcher can rebuild the
   target file. A setting ("play with my custom fighters" / "play with everyone") would make it the player's choice.
3. **Stages.** `fields` is not read: custom stages are not offered.

## Regenerating the built-in roster

Unchanged (`EMBER_PICKS.md`, "Regenerate"). A new community release with more fighters still gets its own generated
roster and patch target; until then this build shows its extra fighters as custom fighters, if its `const.lua` keeps
the 55 in place.
