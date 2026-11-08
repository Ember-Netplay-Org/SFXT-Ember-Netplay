# SFxT Ember Netplay on Linux and the Steam Deck

SFxT Ember runs under Proton, in the same Wine prefix as Street Fighter X Tekken. The launcher, the sidecar, Ember's
`xlive.dll` and `sfxt-bridge.exe` all run inside that prefix, exactly as on Windows. You need the game, either the
Steam version (app 209120) or the Community Fix v1.1 copy, plus Steam with Proton. Nothing else is needed.

## 1. Run the game once

**Steam version.** Install Street Fighter X Tekken from Steam. Under Properties → Compatibility, force Proton
Experimental (or the Proton you normally use). Start the game once, so that Steam creates its prefix at
`steamapps/compatdata/209120/pfx`, then quit.

**Community copy.** Put the game folder (the one that has `SFTK.exe`) somewhere under your home folder, for example
`~/Games/Street Fighter X Tekken`. Use a path without quotes, `$`, `\`, `&` or `!`. Ember never writes into this
folder.

## 2. Install with the script

Download `install-linux.sh` and `steam-shortcut.py` from the
[releases page](https://github.com/FRaccie/SFXT-Ember/releases) into one folder, then run:

```sh
bash install-linux.sh                       # the Steam version
bash install-linux.sh --game-dir ~/Games/"Street Fighter X Tekken"   # a Community copy
```

The script works through these steps:

1. It finds Steam: a native install, Flatpak or Snap. You can also set `STEAM_ROOT=/path/to/Steam`.
2. It finds the library that holds the game and the game's Proton prefix.
3. It downloads the newest numbered build (the nightly only when there is none yet) and checks it against the
   published SHA-256. A nightly stops playing online 7 days after it was built; a numbered build does not.
4. It extracts the build:
   - Steam version: to `compatdata/209120/pfx/drive_c/SFxT-Ember`, the game's own prefix.
   - Community copy: to `~/Games/SFxT-Ember`.
5. If Steam is closed, it adds the Steam entry. The entry is called **SFxT Ember Netplay**. It gets the launch line,
   Proton, the SFxT Ember icon (the Deck's left bar and list view), and the library pictures (capsule, tile, banner,
   logo).

If Steam is running, the script prints the manual steps of section 3 instead. On a Deck, switch to Desktop Mode, quit
Steam from its tray icon, and run the script again.

It needs `python3` and `curl`. A Steam Deck has both.

| Option | What it does |
|---|---|
| `nightly`, `1.0.0` | installs that build instead of the default: the newest numbered build, else the nightly |
| `--zip FILE` | installs a zip you already downloaded (it checks the `-SHA256SUMS.txt` next to the zip) |
| `--entry game` | no new entry: the game's own Steam entry starts SFxT Ember (see the variant below) |
| `--entry none` | no Steam entry, only the files |
| `--name NAME`, `--proton TOOL` | the entry's name; the compatibility tool, such as `proton_9` |
| `--dest DIR` | installs somewhere else (never inside the game's folder) |
| `--dry-run` | shows what the script would find and write, and changes nothing |

Run the script again to update. Your own files in the install folder are kept, `sfxt.env` among them.

Every Steam file the script changes keeps a `.bak` copy next to it. These files are
`userdata/<id>/config/shortcuts.vdf`, `config/config.vdf`, and, for `--entry game`, `localconfig.vdf`.

## 3. The Steam entry by hand

You only need this when the script could not add the entry.

1. Steam → **Add a Non-Steam Game** → Browse → `.../pfx/drive_c/SFxT-Ember/sfxt-ember-launcher.exe`.
2. Properties → **Launch options**. For the Steam version, use the game's compatdata folder (everything before
   `/pfx`) and the game's folder:

   ```
   STEAM_COMPAT_DATA_PATH="/path/to/steamapps/compatdata/209120" %command% --game "Z:/path/to/steamapps/common/Street Fighter X Tekken"
   ```

   For a Community copy, use only `%command% --game "Z:/home/you/Games/Street Fighter X Tekken"`.

   `Z:` is how Wine sees the Linux root. The launcher runs inside Proton, so it cannot read the Linux Steam libraries
   by itself and needs the `--game` path.
3. **Compatibility** → force the same Proton as the game. Without this, the entry does nothing.

Press Play. The launcher starts the game with Ember.

The pictures are in `assets/brand/` of the source: `sfxt-ember-icon.png`, `-wide.png`, `-portrait.png`,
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

## On the Deck

- **Room codes:** hold **Steam** and press **X** for the on-screen keyboard. With an external pad, use Guide + X
  (Xbox style) or PS + Square.
- **Settings without a keyboard:** put `KEY=VALUE` lines in `sfxt.env` next to the launcher, for example
  `SFXT_DELAY=2`. The launcher reads that file before it starts the game.

## Your files

All paths below are in the prefix: the game's prefix, or the entry's own prefix
`compatdata/<entry id>/pfx` for a Community copy.

- **Logs:** `pfx/drive_c/users/steamuser/AppData/Roaming/sfxt/`. The game's log is `sfxt.log` (`sfxt.prev.log` is the
  run before). The launcher's log is `sfxt-launcher.log`. Include them when you report a problem.
- **Crash reports:** these are sent automatically, as on Windows. To turn them off, create an empty
  `sfxt-ember-no-reports.txt` in the same folder.

## Differences from Windows

- The launcher gets the game's folder with `--game`, because Wine's registry knows no Steam libraries. The script
  writes it into the launch line for you.
- The Windows setup (`-setup.exe`) is not used. Install from the zip, which is what the script does.
- All players in a room need the same build. Update when the Windows players do.

## Uninstall

Remove the Steam entry, or clear the game's launch options for `--entry game`. Then delete the `SFxT-Ember` folder.
Your logs are in `AppData/Roaming/sfxt` inside the prefix.

## Credits

The install method, the script and the Steam shortcut writer come from SF4 Ember's Linux guide. The method of
running Proton in the game's own prefix was worked out by Discord user **@gyro bart** for SF4 Ember.
