# SFxT Ember Netplay

Rollback netplay for **Street Fighter X Tekken** (PC, 32-bit) on the Ember library, the library SF4 Ember and SFV Ember
use. Current version: Beta 16 (1.0.0-beta.16). It carries on the numbering of the 1.0.0-beta builds before it (Beta 15
and older) and replaces them; their rooms and this one's do not meet. A match is the game's own offline Versus started by the injected sidecar from
the room's picks, with Ember's own GGPO rollback over the game's mementos; the game's native online mode is not used.
Players use Ember's screens over the game (F10, or Start on a pad at the main menu): Online play, private rooms joined
by invitation with tables, Arcade and King of the hill floors, Ember's picker with a picture of every costume, room
and fight chat, Training with Ember's lab.

- **Supported game**: the community "Complete PC Fix" v1.2 only (not the Steam copy). Both peers run the same build.
- **Crashes** are logged to `%APPDATA%\sfxt\sfxt.log` (access violations, pure virtual calls, a stuck game thread);
  nothing is uploaded.
- **Developer switches**: [docs/guides/DEV_SWITCHES.md](docs/guides/DEV_SWITCHES.md).

Beta builds come from this repository's Releases: extract the zip into its own folder and start
`sfxt-ember-launcher.exe`. Player notes:
[docs/PLAYER_README.txt](docs/PLAYER_README.txt) and [docs/BETA_NOTES.txt](docs/BETA_NOTES.txt). Betas 1 to 15
are at [FRaccie/SFXT-Ember](https://github.com/FRaccie/SFXT-Ember).

## Layout

| Path | What |
|---|---|
| `src/sfxt/` | Launcher and sidecar: fast boot, the game's data and patch, crash and hang records, the match start |
| `src/ember/` | SFxT's adapter for the Ember library: shell, rooms, picker, costumes and pictures, training, settings, player name |
| `src/netplay/`, `src/battle/`, `src/game/` | The rollback core over the game's mementos, the battle seam, the room battle |
| `src/lab/` | The in-game lab and rollback self-test |
| `src/xlive/` | Ember's `xlive.dll`: all GFWL ordinals answered offline |
| `assets/` | Brand marks and the costume cut-out pictures (`assets/looks`) |
| `docs/design/` | Design documents (`EMBER_*.md` for the Ember port; `SFXT_ONLINE.md` and `docs/design/online/` are kept as the record of the earlier native-online design) |
| `cmake/`, `tests/` | Build modules and tests |
| `scripts/` | `build.ps1`, `package.ps1`, the drop-in installer, the Linux installer, the patch tools |
| `tools/` | Rollback and determinism test tools (see `tools/README.md`) |
| `installer/` | Inno Setup script (not compiled for this beta) |

## Build

A project of its own on the Ember library, as SFV Ember is. The library is the submodule `ember/`; `scripts/build.ps1`
uses it unless `-EmberRoot` (or `SFXT_EMBER_ROOT`) names another checkout, uses the manifest `vcpkg.json` with the library's overlay ports and its x86
triplet, and builds for x86 only. Windows needs Visual Studio 2022+ (C++ workload) and vcpkg; the Linux build PC
cross-compiles with clang-cl and runs the tests through Wine
([docs/guides/LAPTOP_BUILD.md](docs/guides/LAPTOP_BUILD.md)).

The submodule is branch `sfxt/lib` of [Ember-Netplay-Org/SF4-Ember-Netplay](https://github.com/Ember-Netplay-Org/SF4-Ember-Netplay),
pinned for Beta 16 at library commit `bff2daa63` (tag `sfxt-lib-0.1.0-beta.2`):

```powershell
git clone --recurse-submodules https://github.com/Ember-Netplay-Org/SFXT-Ember-Netplay
cd SFXT-Ember-Netplay
scripts\build.ps1 -Vcpkg C:\path\to\vcpkg   # out\sfxt\SfxtLauncher.exe, SfxtSidecar.dll, SfxtPatch.exe, xlive.dll; then ctest
```

In a clone made without `--recurse-submodules`, run `git submodule update --init` first. To move the library on, check
out the new commit in `ember/` and commit the submodule.

`scripts/package.ps1` makes the player zip from a player build; it refuses a lab build, failed tests or changed source,
and writes a build receipt (`build-provenance.json`, `BUILD_INFO.txt`, `MANIFEST.txt`). The version is `SFXT_VERSION`
in `CMakeLists.txt`.

## Portable / drop-in

An option next to the launcher for a portable folder: `SFTK.exe` started by itself starts Ember, as XLiveLessNess did.
Ember's `xlive.dll` replaces XLiveLessNess's in the game folder, an `ember.ini` beside it names the Ember folder
(`EmberDir=..\SFxT Ember`), and its `DllMain` points the exe's entry point at a stub that loads the sidecar before any
game code (`src/xlive/dll/DropIn.hxx`). `Install-DropIn.ps1` (in the zip; `scripts/portable/`) checks the game exe, the
release and the patch data, then sets it up or removes it. Guide: [docs/guides/PORTABLE.md](docs/guides/PORTABLE.md).

## Credits

Started from FRaccie's SFxT Ember Netplay (the address work, the patch and the reverse-engineering record); builds on
the Ember library from SF4 Ember Netplay (MIT). Third-party components in `THIRD_PARTY_NOTICES.md`.

## License

MIT, see `LICENSE`. Not affiliated with CAPCOM or Bandai Namco.
