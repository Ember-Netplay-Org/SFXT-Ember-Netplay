# SFxT Ember Netplay on Linux and the Steam Deck

SFxT Ember runs under Proton, in the same Wine prefix as Street Fighter X Tekken. The launcher, the sidecar, Ember's
`xlive.dll` and `sfxt-bridge.exe` all run inside that prefix, exactly as on Windows. You need the game and Steam with
Proton, nothing else. The game can be:

- **the Steam version** (app 209120), or
- **the Complete PC Fix v1.2 copy** (Community Fix v1.2 / PC Complete Edition v1.2), a folder with `SFTK.exe` that is
  not Steam's. Only v1.2 plays online from Beta 14 on; a v1.1 copy starts offline and the launcher says to update it.

Ember never changes the game's files. It goes into a folder of its own, gives the game its own `xlive.dll` at start
(the game's own, XLLN on a Community copy, stays where it is), and lines the game data up with the Ember SFxT Patch
from an overlay in its own folder.

## 1. Run the game once

**Steam version.** Install Street Fighter X Tekken from Steam. Under Properties → Compatibility, force Proton
Experimental (or the Proton you normally use). Start the game once, so that Steam creates its prefix at
`steamapps/compatdata/209120/pfx`, then quit.

**Community copy.** Put the game folder (the one that has `SFTK.exe`) somewhere under your home folder, for example
`~/Games/Street Fighter X Tekken`. Use a path without quotes, `$`, `\`, `&` or `!`.

## 2. Install

Pick one of these. They run the same script and do the same thing.

- **Steam Deck, double click.** In Desktop Mode, download `install-sfxt-ember.desktop` from the
  [releases page](https://github.com/FRaccie/SFXT-Ember/releases) (under Assets), open the Downloads folder and
  double-click it. KDE asks whether to start "Install SFxT Ember Netplay": choose **Continue**. A terminal downloads
  the installer and the build and ends with "Play "SFxT Ember Netplay" from your Steam library". Press Enter to close
  it.
- **The two scripts.** Download `install-linux.sh` and `steam-shortcut.py` from the releases page into one folder,
  then run:

  ```sh
  bash install-linux.sh                       # finds the game: Steam's, else a Community copy
  bash install-linux.sh --game-dir ~/Games/"Street Fighter X Tekken"   # this Community copy
  ```
- **A zip you already have.** Extract `sfxt-ember-<version>.zip` anywhere and run `bash linux/install-linux.sh`
  from it. It installs that package. `--zip FILE` with the downloaded scripts does the same.

The script works through these steps:

1. It finds Steam: a native install, Flatpak or Snap. You can also set `STEAM_ROOT=/path/to/Steam`.
2. It finds the game: the Steam library that holds app 209120 and its Proton prefix, else the one Community copy
   under `~/Games`, your home folder or a memory card. With several copies it lists them and asks for `--game-dir`.
   It names the `SFTK.exe` it found (Complete PC Fix `13d70093`, or `fc1d9604` with the XLLN quick patch; Steam
   `e1b987b6`) and refuses retail 1.0.
3. It downloads the newest numbered build (the nightly only when there is none yet) and checks it against the
   published SHA-256. A nightly stops playing online 7 days after it was built; a numbered build does not.
4. It extracts the build:
   - Steam version: to `compatdata/209120/pfx/drive_c/SFxT-Ember`, inside the game's own prefix.
   - Community copy: to the folder `SFxT-Ember` beside the game's folder (`~/Games/SFxT-Ember` for
     `~/Games/Street Fighter X Tekken`). Never inside it: the package's `xlive.dll` would replace the game's.
5. It adds the Steam entry **SFxT Ember Netplay**, with the launch line, Proton, the SFxT Ember icon (the Deck's left
   bar and list view), and the library pictures (capsule, tile, banner, logo). Steam rewrites its files when it
   exits, so a running Steam is closed first (in Game Mode, its service) and started again afterwards.

It needs `python3` and `curl`. A Steam Deck has both. The game must not be running.

| Option | What it does |
|---|---|
| `nightly`, `1.0.0` | installs that build instead of the default: the newest numbered build, else the nightly |
| `--zip FILE` | installs a zip you already downloaded (it checks the `-SHA256SUMS.txt` next to the zip) |
| `--game-dir DIR` | the game folder to use: a Community copy (it gets the entry's own Proton prefix) |
| `--patch-reference DIR` | a Complete PC Fix v1.2 folder (a v1.1 one is ignored): a Steam copy lacks part of the data the Ember SFxT Patch lines up (the five extra characters, costume 03), and the launcher takes it from there. Read only |
| `--entry game` | no new entry: the game's own Steam entry starts SFxT Ember (see the variant below) |
| `--entry none` | no Steam entry, only the files |
| `--name NAME`, `--proton TOOL` | the entry's name; the compatibility tool, such as `proton_9` |
| `--dest DIR` | installs somewhere else (never inside the game's folder) |
| `--keep-steam` | never closes Steam: while it runs, the script prints the manual steps of section 3 instead |
| `--dry-run` | shows what the script would find and write, and changes nothing |

Run the script again to update. Your own files in the install folder are kept, `sfxt.env` and the patch overlay among
them.

Every Steam file the script changes keeps a `.bak` copy next to it. These files are
`userdata/<id>/config/shortcuts.vdf`, `config/config.vdf`, and, for `--entry game`, `localconfig.vdf`.

**Flatpak Steam** sees only its own folders and its libraries. For a Community copy elsewhere the script prints the
command that gives it access, once:

```sh
flatpak override --user --filesystem="$HOME/Games" com.valvesoftware.Steam
```

## 3. The Steam entry by hand

You only need this when the script could not add the entry.

1. Steam → **Add a Non-Steam Game** → Browse → `.../pfx/drive_c/SFxT-Ember/sfxt-ember-launcher.exe` (for a Community
   copy, `.../SFxT-Ember/sfxt-ember-launcher.exe` beside the game).
2. Properties → **Launch options**. For the Steam version, use the game's compatdata folder (everything before
   `/pfx`) and the game's folder:

   ```
   STEAM_COMPAT_DATA_PATH="/path/to/steamapps/compatdata/209120" %command% --game "Z:/path/to/steamapps/common/Street Fighter X Tekken"
   ```

   For a Community copy, use `SFXT_EMBER=1 %command% --game "Z:/home/you/Games/Street Fighter X Tekken"` (keep the variable in front: with `%command%` first, Steam runs the arguments as the command and the game never starts). Add
   `--patch-reference "Z:/path/to/Complete Edition"` after it to name a reference folder.

   `Z:` is how Wine sees the Linux root. The launcher runs inside Proton, so it cannot read the Linux Steam libraries
   by itself and needs the `--game` path.
3. **Compatibility** → force the same Proton as the game. Without this, the entry does nothing.

Press Play. The launcher starts the game with Ember.

The pictures are in the package's `assets/brand/` folder: `sfxt-ember-icon.png`, `-wide.png`, `-portrait.png`,
`-hero.png` and `-logo.png`. To use them, go to Properties → the entry's artwork → Set custom artwork.

### Variant: the game's entry starts SFxT Ember

Run `bash install-linux.sh --entry game`. This adds no second entry. Instead, it sets the launch options of Street
Fighter X Tekken, so Play on the game starts the launcher, which starts the game. The game keeps its artwork,
playtime, overlay and controller layout. The launch line swaps `SFTK.exe` for the launcher, inside Proton's own
command:

```
bash -c 'exec "${@/*[Ss][Ff][Tt][Kk].[Ee][Xx][Ee]//path/to/pfx/drive_c/SFxT-Ember/sfxt-ember-launcher.exe}" --game "Z:/path/to/steamapps/common/Street Fighter X Tekken"' -- %command%
```

To get the plain game back, clear the launch options.

## Playing

Play **SFxT Ember Netplay** from the library, in Desktop Mode or Game Mode. The first start can take a while: the
launcher checks the game data and builds the patch overlay when files differ. Then the game goes straight to its
main menu. The main menu's online item opens the room screen (host a room, browse rooms, paste a code and join); with a keyboard, **F10** opens it too, as on Windows.

- **Room codes:** hold **Steam** and press **X** for the on-screen keyboard. With an external pad, use Guide + X
  (Xbox style) or PS + Square.
- **Settings without a keyboard:** put `KEY=VALUE` lines in `sfxt.env` next to the launcher, for example
  `SFXT_FAST_BOOT=0` to see the game's own intro again. The launcher reads that file before it starts the game.
- **From a terminal:** the script prints the entry's `steam://rungameid/<id>`; `steam steam://rungameid/<id>` starts it.

## Your files

All paths below are in the prefix: the game's prefix, or the entry's own prefix `compatdata/<entry id>/pfx` for a
Community copy. The script prints the full path at the end.

- **Logs:** `pfx/drive_c/users/steamuser/AppData/Roaming/sfxt/`. The game's log is `sfxt.log` (`sfxt.prev.log` is the
  run before). The launcher's log is `sfxt-launcher.log`, Ember's xlive's is `xlive.log`. Include them when you report
  a problem.
- **Crash reports:** these are sent automatically, as on Windows. To turn them off, create an empty
  `sfxt-ember-no-reports.txt` in the same folder.

## Differences from Windows

- The launcher gets the game's folder with `--game`, because Wine's registry knows no Steam libraries. The script
  writes it into the launch line for you.
- The Windows setup (`-setup.exe`) is not used. Install from the zip, which is what the script does.
- No firewall rule is needed: Linux does not block the bridge's UDP by default.
- All players in a room need the same build. Update when the Windows players do.

## Uninstall

Remove the Steam entry (its gear → Manage → Remove non-Steam game), or clear the game's launch options for
`--entry game`. Then delete the `SFxT-Ember` folder. Your logs are in `AppData/Roaming/sfxt` inside the prefix.

## Credits

The install method, the script and the Steam shortcut writer come from SF4 Ember's Linux and Steam Deck installers.
The method of running Proton in the game's own prefix was worked out by Discord user **@2000tears** for SF4 Ember.
