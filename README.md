# SFxT Ember Netplay

Rollback netplay for **Street Fighter X Tekken** on Windows. This branch is for **Beta 26** testing.
You need the community **Complete PC Fix v1.2**, not the Steam version. The game is not included.

[Download SFxT Ember](https://github.com/Ember-Netplay-Org/SFXT-Ember-Netplay/releases) and extract the zip
to its own folder outside the game. Run `sfxt-ember-launcher.exe`. Everyone in a room needs the same version;
older betas use separate rooms. Press F10 or Start at the main menu to open Ember.

- Join a [public room](https://embernetplay.link/rooms?game=sfxt) or invite friends to a private one. Play 1v1,
  team up for 2v2 Tag or Scramble, watch a 1v1 or train while you wait. Private Classic tables also offer
  Tag 2v1 and co-op training against a stationary team.
- Open **Home > Replays** to review a match, practise either side of a 1v1, build a playlist or export MP4s.
  Matches shared on the [Replay Channel](https://sfxt-bridge.embernetplay.link/archive/) are public.
- See the [player guide](docs/PLAYER_README.txt) and [release notes](docs/BETA_NOTES.txt) for setup and support.
  Logs are in `%APPDATA%\sfxt`. You can turn off automatic crash and desync reports in Settings.

Ember runs the game's offline Versus with GGPO rollback over the game's mementos, not the native online mode.
See [developer switches](docs/guides/DEV_SWITCHES.md) for diagnostics.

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
| `installer/` | Inno Setup script (not part of the player zip) |

## Build

A project of its own on the Ember library, as SFV Ember is. `scripts/build.ps1` takes the library checkout with
`-EmberRoot` (or `SFXT_EMBER_ROOT`), uses the manifest `vcpkg.json` with the library's overlay ports and its x86
triplet, and builds for x86 only. Windows needs Visual Studio 2022+ (C++ workload) and vcpkg; the Linux build PC
cross-compiles with clang-cl and runs the tests through Wine
([docs/guides/LAPTOP_BUILD.md](docs/guides/LAPTOP_BUILD.md)).

Use the matching Ember library (`sfxt/lib`). Released betas pair `v1.0.0-beta.N` with `sfxt-lib-1.0.0-beta.N`.
For an unreleased build, use the corresponding development checkout instead of a release tag.

```powershell
git clone -b sfxt/lib https://github.com/Confetti3/SF4-Ember-Netplay ember-library
scripts\build.ps1 -EmberRoot C:\path\to\ember-library -Vcpkg C:\path\to\vcpkg   # out\sfxt\SfxtLauncher.exe, SfxtSidecar.dll, SfxtPatch.exe, xlive.dll; then ctest
```

`scripts/package.ps1` makes the player zip from a player build; it refuses a lab build, failed tests or changed source,
and writes a build receipt (`build-provenance.json`, `BUILD_INFO.txt`, `MANIFEST.txt`). The version is `SFXT_VERSION`
in `CMakeLists.txt`.

## Portable / drop-in

An option next to the launcher for a portable folder: `SFTK.exe` started by itself starts Ember, as XLiveLessNess did.
Ember's `xlive.dll` replaces XLiveLessNess's in the game folder, an `ember.ini` beside it names the Ember folder
(`EmberDir=..\SFxT Ember`), and its `DllMain` points the exe's entry point at a stub that loads the sidecar before any
game code (`src/xlive/dll/DropIn.hxx`). `scripts/portable/Install-DropIn.ps1` checks the game exe, the
release and the patch data, then sets it up or removes it. Guide: [docs/guides/PORTABLE.md](docs/guides/PORTABLE.md).

## Credits

Started from FRaccie's SFxT Ember Netplay (the address work, the patch and the reverse-engineering record); builds on
the Ember library from SF4 Ember Netplay (MIT). Third-party components in `THIRD_PARTY_NOTICES.md`.

## License

MIT, see `LICENSE`. Not affiliated with CAPCOM or Bandai Namco.
