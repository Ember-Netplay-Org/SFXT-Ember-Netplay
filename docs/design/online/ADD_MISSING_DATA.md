# Adding a Steam copy's missing E1 files to a normal install

Status: design, 2026-11-16 (owner's question: how to add the missing files to a normal install). Not scheduled;
package ADD-MISSING-DATA in BUILD_PLAN, after the beta. No code yet. The plumbing exists; this is UX + guidance.

## 1. The problem, precisely

The Ember SFxT Patch target is **E1** = the Community Fix v1.1 / PC Complete Edition v1.1 data (EMBER_PATCH.md).
A player's install reaches E1 through an **overlay** the launcher builds from the player's own files plus Ember's
small deltas — the game folder is never written. By what the player has:

- **Fix v1.1 / Complete Edition:** already E1, no overlay needed.
- **Steam:** ~99 of 2,619 files cannot be built from Steam's own data — the five PS3/Vita characters and costume 03,
  plus the 12 DLC unlock flags in `const.lua`. The overlay builder reports `missing > 0`.

A player missing files cannot join rooms: the room's fingerprint refuses unequal gameplay data, by design (a match
never starts on data that would desync). So "add the missing files" is really "let a Steam player reach E1."

## 2. What already exists (the mechanism)

- **The overlay builder** reports exactly what is missing (`patch::BuildResult{ have, kept, copied, patched,
  fromReference, missing, missingPaths }`).
- **The reference folder**: `SfxtLauncher.exe --patch-reference "<a Complete Edition v1.1 folder>"`, remembered in
  `patch\reference.txt` (`Launcher.cxx:131-154`). Files whose hash matches the target are copied from there into the
  overlay. With a Fix v1.1 copy as reference, **0 missing** (EMBER_PATCH.md: "With the Fix v1.1 copy as reference: 0
  missing").
- On the Deck/Linux the same thing is a launch option (`--patch-reference "Z:/path/..."`, LINUX.md).

So a player who owns any Complete Edition v1.1 copy can already add the missing files today. The reference is used
once; it is not consumed and the game folder is not touched.

## 3. What is missing (the UX gap)

Today a missing-data start only **logs** `patch: N files missing (first ...): start with --patch-reference <a
Complete Edition v1.1 folder>` and boots anyway. The player sees nothing, reaches the menus, then a room refuses
them with no explanation. The fix is to surface and guide, not to add new patch machinery:

1. **Tell the player, in the room screen.** A blocker banner (the SFXT-SHELL banner pattern, beside "no save yet"
   and the fingerprint warning): "Your copy is missing data for the five extra characters. Point Ember at a Street
   Fighter X Tekken Complete Edition folder to add them." Rooms wait until the data is complete, the same gate the
   no-save banner uses, so a match never starts on unequal data.
2. **Make providing the source one step.** A folder picker on Windows that writes `reference.txt` (the Deck already
   has the launch option). Asked once, remembered.
3. **Auto-find a likely source.** Check common locations — another SFxT install, a Steam DLC depot that holds the
   character files — and offer it, so most players never browse.

## 4. What cannot be done, and why

- **We never ship the files.** They are Capcom's game data; CLAUDE.md and EMBER_PATCH.md forbid Ember shipping any
  Capcom file. The whole patch design (deltas + reference, never assets) exists to avoid distributing them. Putting
  the 99 files in the package is off the table by rule, not difficulty.
- **The DLC flags are not the blocker.** The 12 DLC unlock flags in `const.lua` are config E1 sets, and Ember's xlive
  already answers the licence queries, so DLC is unlocked regardless of them (Content.cxx). Only the genuine character
  and costume **assets** (models, textures, voices) need a reference.
- **The honest limit.** A Steam-only player who has never owned a Complete Edition copy still has to obtain one. This
  package makes providing it painless; it cannot manufacture the data. That is a content-ownership reality, not a
  tooling gap. The community's move to the Complete Edition (EMBER_PATCH.md) means most players have a copy.

## 5. The improvement, scoped

Package **ADD-MISSING-DATA** (BUILD_PLAN, after the beta; fits with FIRST-START, which adds the same "rooms wait until
the game is ready" gate): surface `missing > 0` as a room-screen banner, a one-time folder picker that writes
`reference.txt`, optional auto-find, and the guide step. No new patch mechanism, no wire change, no Capcom files.
