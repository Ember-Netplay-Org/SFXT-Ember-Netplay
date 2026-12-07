# The menu backdrop

Kate (2026-12-05): "the game's own art in the background like SF4 and SFV". Behind every full-window page of Ember's menu
over the game's main menu, SFxT Ember shows the game's own pictures, one held for 25 s and then cross-faded into the next,
under the page's scrim. Kate (2026-12-06): the menu artwork (assets/brand/sfxt-ember-menu-background.png) replaces Ember's
background and is what a player sees on loading the mod; the gallery starts once they open the next page. Settings >
Interface > Look > Background artwork chooses (PlayerPreferences::backdropMode, the library's `common/BackdropMode.hxx`):

- **Static**: the menu artwork alone.
- **Static, then gallery** (the default): the menu artwork on the page the menu opens on; from the next page on, the game's
  pictures, fading in over the menu artwork, for the rest of the session.
- **Gallery**: the game's pictures from the start.

Before the first picture has loaded, and wherever the backdrop is not drawn, the menu artwork shows. A profile saved with
the old on/off switch off reads as Static.

## What runs where

The backdrop is the library's, the same as SF4 Ember's:

| Part | Where | What it does |
|---|---|---|
| `ui/MenuBackdrop` | library, in the game | The cycle, the loads, the scrim, the drawing. Installed with a catalog. |
| `common/MovieFrames` | library | What a catalog is (`Catalog`, `Still`, `Frame`) and its rules (`CatalogValid`). |
| `platform/MovieFrameService` | library, in the launcher | Decodes one movie frame at a time with Media Foundation into Ember's cache folder. |
| `src/ember/SfxtBackdrop` | here | SFxT's catalog: the stills and the frames. |
| `src/ember/SfxtOverlay` | here | Installs the backdrop with the catalog when it makes the art, and lets the pictures go with the art. |
| `src/ember/SfxtShell` | here | Each frame, before the shell draws: where the menu is, the setting, the page. |
| `src/sfxt/Launcher.cxx` | here | Starts the frame decoder for each start of the game, for as long as the game runs. |

The game never decodes video: its decoder's modules and buffers would take address space the 32-bit game runs short of.
The game asks the launcher for a frame through a small named mailbox (`platform/MovieFrameMailbox.hxx`,
`Local\SFxTEmberMovieFrame-<game pid>`), the launcher writes the frame as a JPEG to
`%LOCALAPPDATA%\SFxTEmber\backdrop-frames-1`, and the game reads the file like any other picture. Both names come from the
product's identity (`objectStem`, `appDataFolder`), so SFxT Ember never meets SF4 Ember's mailbox or cache. A frame decoded
once is a file for every later session. The launcher decodes only a frame of SFxT's list.

## The pictures

- **Stills**: the eleven stage paintings of the battle's comment screen, `resource/CMN/ui/battle/comment/bg/<stage>.emz`
  (entry `stage_bg.dds`). Each fills 1024 by 960 of a 1024 by 1024 texture; the black band below is not drawn
  (`Still::paintedHeight`). The main menu's own archives are sprite atlases, not paintings.
- **Frames**: 81 frames of the prologues (`stream/CMN/movie/prologue/xpl_*.wmv`, 1280x720) and the opening
  (`stream/CMN/movie/opening/xop_01.wmv`, 1920x1080, fitted to 1280x720). Chosen from contact sheets of every movie, a
  frame each 3 s: the painted scenes, the fighters' poses and the pairs; no lettering, no fades, no face filling the
  screen. The prologues share their Pandora's box opening, kept a few times only.
- **Never an ending.** `stream/CMN/movie/ending` shows how each story ends. The library's rules refuse any movie that is
  not a prologue or an opening, and the tests check the list (tests/ember/SfxtBackdropTests.cxx).

The picks for review are in `D:\sfxt-release\backdrop-preview\` (the frames' sheet, the stills' sheet and mock shots under
SFV Ember's and SF4 Ember's scrims).

## Fallback

Never an error the player sees. A picture that does not load is skipped. With no decoder (Windows N without the Media
Feature Pack, Wine without its WMV decoder), no launcher (the game started some other way) or three frames failing in a
row, the frames are given up for the session and the stage paintings hold the screen. With those failing too, SFxT
Ember's own background shows. The launcher's log (`sfxt-launcher.log`) says why frames were not decoded; the sidecar's log
says what the backdrop gave up.

## Memory

At most two pictures alive (1280 wide at most), the one faded out let go at once, both let go 5 s after the backdrop was
last drawn, and all of them when the setting is set to Static or the device changes.
