# SFxT Ember ranks: the game's Battle Class

Status 2026-12-04, branch `ember/ranks`. The maintainer's decision: "Ranks should follow what the game uses natively."
The research behind this is `notes\sfxt\RANKS.md` (desktop workspace).

## 1. What the client does (built)

**The ladder.** The bridge rates every game's public room games in the same ten bands (the library's
`docs/design/SKILL_BADGE.md`); SFxT Ember names and draws band n as the game's Battle Class n, as SFV Ember draws its
bands as SFV's leagues (one band per class). The table is `src/ember/SfxtRanks.hxx`, handed to the library through
`Branding::rankingClasses` (`SfxtProduct.cxx`):

| Band | Rating (the bridge's shared floors) | Class | Emblem entry |
|---|---|---|---|
| 1 | below 1025 | D | `class_icon_d.dds` |
| 2 | 1025 | D+ | `class_icon_dplus.dds` |
| 3 | 1150 | C | `class_icon_c.dds` |
| 4 | 1275 | C+ | `class_icon_cplus.dds` |
| 5 | 1400 (a new player's 1500 is here) | B | `class_icon_b.dds` |
| 6 | 1525 | B+ | `class_icon_bplus.dds` |
| 7 | 1650 | A | `class_icon_a.dds` |
| 8 | 1775 | A+ | `class_icon_aplus.dds` |
| 9 | 1900 | Master | `class_icon_master.dds` |
| 10 | 2025 | Grand Master | `class_icon_gm.dds` |

The order is the game's own class table (`CLASS_D` .. `CLASS_GM`, the player-record menu, Steam 0x8F5D20). The letter
classes are the game's tokens (its text has no word for them; the emblem carries the letter); Master and Grand Master
come from the shared catalog (`class.master`, `class.grand_master`), so they read in the player's language.

**The emblems** are the game's art, read at run time from the running game's own folder (`sfxt::game::GameFolder()`,
through the picture store's root, `overlay::ArtRoot`) and never shipped: the ten 64x64 DXT1 entries of
`CMN/ui/common/class_icon_tex/class_icon_tex.emz` (the patch layer's copy first, as the game reads it). The reader is
the picker's (`SfxtArchive`, `SfxtDds`): `ArtIndex::ClassEmblem` names the entry, `PictureStore::Emblem` decodes it on
the decoder's thread and cuts it to its painted shape (`CroppedToInk`: the letter emblems are 63x54 of paint, the
crowns 51x51 off centre in their canvases). The library draws an emblem wherever Ember shows a class: the seats and
Members rows, a member's card, the player's own card, the results (the room after a match), the match HUD's marks, the
Rankings page. A class whose emblem the install lacks shows as its name in a pill; one still decoding shows nothing.

**No rating yet.** The library's rule, unchanged: a player still placing shows "?" in a pill; no badge shows nothing.
A private room shows no classes (the bridge's word only in a public room it admitted).

**Points.** Ember's account points are called BP in the shared catalog; in SFxT, BP is the game's Battle Points, the
currency of its classes. SFxT Ember calls them **AP** (account points), beside FP: one msgid in the product's locale
overlay (`SfxtLocale.inc`, `points.account_label`), which stands in every language (the library's
`LayerProductOverlays`). No library change.

**Not a rank.** The PC benchmark grade (OptionData +0xD4, `$SYSTEM/SystemCRank`, "computer rank" A to E) is a hardware
label; nothing in Ember reads or shows it.

**The game's own BP** (ranked-match Battle Points) is not brought into Ember: the service that kept it is gone, and the
class follows Ember's rating.

**Proof.** Unit tests: the table, band to class and name, emblem names (`SfxtShell`); the archive entry
(`SfxtPickerArt`: `ArtIndex::ClassEmblem`, `CroppedToInk`); the store's emblem (`SfxtPicker`); AP in every language
(`SfxtShell`). The real file: `SfxtArtProbe <game folder> <out>` decodes all ten. Shots: `notes\sfxt\ranks\`.
A lab build stands in for the bridge's classes with `SFXT_DEV_CLASSES` (`docs/guides/DEV_SWITCHES.md`).

## 2. For Kate to deploy (nothing of this is deployed)

Everything below is server work; the client is correct without it (no bridge: no classes, as a private room).

1. **SFxT's bridge.** `EMBER_SERVICE` names `https://sfxt-bridge.embernetplay.link` (`CMakeLists.txt`). It is the
   library's bridge as SFV Ember's is, with its own database, configured for `game = sfxt`. The protocol already knows
   the game (`server/ember/protocol/src/game.rs`, `Game::Sfxt`, roster 55, no Steam door), the room host's `GAMES` has
   `"sfxt"` (`server/ember-rooms/src/config.rs`), and the rating pool is per game (`skill/mod.rs`, migration 058), so no
   bridge code changes: SFxT's public games are rated apart from USF4's and SFV's, in the shared bands and floors
   (`BAND_FLOORS`). Recalibrate the floors for SFxT only after real games (as USF4's were on 2026-11-28).
   Built 2026-12-05 as a staged VPS kit: port 47823 beside 47820 (USF4), 47821 (staging) and 47822 (SFV), the vhost
   `sfxt-bridge.embernetplay.link`, and public rooms for SFxT (decided by Kate on 2026-12-05; `PUBLIC_ROOMS.md`).
2. **The site's board.** In `server/ember-short/deploy/nginx/ember-short-locations.conf`, a `location =
   /rankings-sfxt.json` as `/rankings-sfv.json`'s, proxying `http://127.0.0.1:<sfxt port>/v1/ranking/board/public?game=sfxt`
   with `Host sfxt-bridge.embernetplay.link` and cache key `rankings-sfxt`; `setup.sh`'s list of proxies names it.
3. **The site's page.** In `server/ember-short/deploy/site/assets/rankings.js`, `GAMES.sfxt`:

   ```js
   sfxt: {
     key: 'sfxt', board: '/rankings-sfxt.json', app: 'SFxT Ember', rank: 'class', ranks: 'Battle Classes',
     classes: marks.CLASSES, short: marks.SHORT, tiers: marks.TIERS
   }
   ```

   SFxT's ten names, short labels and colour families are USF4's (same names, same order), so it reuses `marks.js`'s.
   The game is chosen by `/(?:^|[?&])game=sfv(?:&|$)/` today, in `rankings.js` and in `assets/game.js` (which also
   picks the page's look, `html[data-game]` in `site.css`): make both `game=(sfv|sfxt)` and pick `GAMES[match]`; add
   the `data-game="sfxt"` button in `site/pages/rankings.html`, and SFxT's look in `site.css` if it is to have one.
   `marks.js`'s hard-coded USF4 names are right for SFxT; they are wrong only for SFV's pills (a separate fix: pick
   names by game).
4. **Nothing else.** No library change; the emblems stay in the game (the site shows classes as text).

## 3. Not done

- The class names in other languages beyond Master and Grand Master: the game's `ranking_menu.m4s` has only the plus
  classes, Master and Grand Master as text, in its own `.m4s` format, which nothing in Ember reads yet; the letters are
  the same in every language.
- The Steam copy's emblem file (10,934 bytes, probably the `#EMZ` form; `ReadGameFile` expands an `#EMZ`) is untested:
  only the Complete PC Fix v1.2 copy was read.
