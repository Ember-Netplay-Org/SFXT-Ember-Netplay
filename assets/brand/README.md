# SFxT Ember brand artwork

This is SFxT Ember's icon and Steam library artwork. It is derived from Ember's own artwork, and the SF4 Ember
project drew the originals: the mark (火 in an open brush circle) and the ink-landscape menu background. In the
derived files, Ember's orange becomes SFxT's red: the hue is turned and the lightness is kept. This is the same
recolour the room screen applies to Ember's palette (`src/sfxt/ui/RoomScreen.cxx`, `UseLook`). The cream mark and
the ink greys stay as drawn. The wordmark is set in Inter SemiBold (OFL, from `ember/src/ui/fonts`).

| File | Size | Use |
|---|---|---|
| `sfxt-ember.ico` | 16, 24, 32, 48, 64, 128, 256 | Windows icon for the launcher and the installer (wired in by package XD) |
| `sfxt-ember-icon.png` | 256 x 256 | Steam shortcut icon: list view, taskbar, the Deck's left bar |
| `sfxt-ember-wide.png` | 920 x 430 | Steam grid capsule (wide) |
| `sfxt-ember-portrait.png` | 600 x 900 | Steam library tile (portrait) |
| `sfxt-ember-hero.png` | 1920 x 620 | Steam hero banner, no text (Steam places the logo over it) |
| `sfxt-ember-logo.png` | 955 x 400, transparent | Steam logo over the hero; cropped to its content |
| `sfxt-ember-mark.png` | the mark alone, transparent | for guides and the web |
| `sfxt-ember-menu-background.png` | 2048 x 1245 | the shell's menu backdrop (`menuBackdrop` in `src/ember/SfxtProduct.cxx`), copied beside the sidecar into `assets\brand` by the build: the menu artwork (see below) |

## The menu artwork

`sfxt-ember-menu-background.png` is a piece of fan artwork, drawn by request, blue on the left and red on the right; it
is not SFxT Ember's own art. It is as the maintainer supplied it (2026-12-06), scaled to 2048 pixels wide at its own
shape; the shell cover-fits it to the screen. It is checked in as drawn: the script below does not build it, and its artist's signature stays at the lower right.

## Rebuilding

`scripts/brand/build-sfxt-brand.py` (Python with Pillow) rebuilds every file but the menu artwork from the Ember
submodule's `src/ui/ember.png`, `assets/brand/ember-menu-background.png` and `src/ui/fonts/Inter-SemiBold.ttf`. Run it
after any change to those files or to the layout. `--check` rebuilds the files in memory and fails when a checked-in file is
missing, has the wrong size, or differs visibly from the rebuild. `tests/linux/Invoke-LinuxTests.ps1` runs this
check. Normal builds use the checked-in files and need neither Python nor Pillow.

The icon and the Steam artwork use no Capcom or Bandai Namco artwork or logos. "SFxT" appears only as part of the
project's name. The menu artwork shows the game's fighters.
