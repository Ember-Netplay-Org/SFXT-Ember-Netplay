# SFxT Ember Netplay

Rollback netplay for **Street Fighter X Tekken** (PC, 32-bit), being ported onto the Ember library. A match is an
offline Versus battle that the injected sidecar starts from the match's data, with GGPO rollback on the pads over the
game's own mementos; the game's native online mode is not used. Today two copies play such a match paired directly
from the sidecar's F9 developer window; Ember's rooms, shell and rollback session come next
([docs/design/EMBER_PORT_STATUS.md](docs/design/EMBER_PORT_STATUS.md)). Test builds only.

- **Builds**: the Steam `SFTK.exe` and the community Fix v1.1 build, each with its own address table (`Sfxt.hxx`). Both
  peers must run the same one.
- **Crashes** are logged to `sfxt.log` (access violations, pure virtual calls, a stuck game thread); nothing is uploaded.
- **Developer switches**: [docs/guides/DEV_SWITCHES.md](docs/guides/DEV_SWITCHES.md).

Downloads for players: [FRaccie/SFXT-Ember](https://github.com/FRaccie/SFXT-Ember) (releases only, no code).
Player instructions: [docs/PLAYER_README.txt](docs/PLAYER_README.txt).

## Layout

| Path | What |
|---|---|
| `src/sfxt/` | Launcher and sidecar: GGPO rollback on the game's mementos, the forced Versus match, fast boot, the F9 developer pair and the lab |
| `src/xlive/` | Ember's `xlive.dll`: all 114 GFWL ordinals answered offline (no network, no LIVE session) |
| `rust/sfxt-bridge/` | The Iroh bridge of the native online flow (not built, not used by the sidecar) |
| `server/sfxt-rooms/` | The public room list service of the native online flow (not used) |
| `docs/design/SFXT_ONLINE.md` | The native online design, kept as the reverse-engineering record (plan: `docs/design/online/`) |
| `docs/design/online/ROOM_CONNECT_UX.md` | The native online player journey (history) |
| `src/ember/` | SFxT's adapter for the Ember library: the roster and the pick codec (`SfxtRoster`, `SfxtPick`) |
| `cmake/`, `tests/` | The build's modules (`sfxt_<NN>_<name>.cmake`) and SFxT's tests, one `.cmake` per area; the one area the build PC cannot run is parked in `CMakeLists.txt` |
| `installer/` | Inno Setup script |
| `scripts/` | Build, package, release; `ci/` for the runner |

## Build

A project of its own on the Ember library (the maintainer's checkout, branch `sfxt/lib`; `cmake/ember-library`), as SFV Ember
is. `scripts/build.ps1` names it with `-EmberRoot` (or `SFXT_EMBER_ROOT`), takes the packages from the manifest
`vcpkg.json` with the library's overlay ports and its x86 triplet, and builds for x86 only. Windows needs Visual Studio
2022+ (C++ workload) and vcpkg; the Linux build PC cross-compiles with clang-cl and runs the tests through Wine
([docs/guides/LAPTOP_BUILD.md](docs/guides/LAPTOP_BUILD.md)).

```powershell
scripts\build.ps1 -EmberRoot C:\path\to\ember-library -Vcpkg C:\path\to\vcpkg   # out\sfxt\SfxtLauncher.exe, SfxtSidecar.dll, SfxtPatch.exe, xlive.dll; then ctest
```

What builds: `SfxtSidecar.dll` (it needs `GGPO.dll` beside it), `xlive.dll` (and its core), `SfxtLauncher.exe`,
`SfxtPatch.exe`, the SFxT adapter and the tests; the Linux install test is parked (it needs WSL). There is no Rust bridge
in the build. `scripts/package.ps1`, `scripts/test.ps1` and the CI workflows still assume the old layout (the bridge,
crashpad). The version is `SFXT_VERSION` in
`CMakeLists.txt`; Ember's service for this product is `https://sfxt-bridge.embernetplay.link` (not deployed yet).

## Portable / drop-in

An option next to the launcher for a portable folder: `SFTK.exe` started by itself starts Ember, as XLiveLessNess did.
Ember's `xlive.dll` replaces XLiveLessNess's in the game folder, an `ember.ini` beside it names the Ember folder
(`EmberDir=..\SFxT Ember`), and its `DllMain` points the exe's entry point at a stub that loads the sidecar before any
game code (`src/xlive/dll/DropIn.hxx`). `Install-DropIn.ps1` (in the zip; `scripts/portable/`) checks the game exe, the
release and the patch data, then sets it up or removes it. Guide: [docs/guides/PORTABLE.md](docs/guides/PORTABLE.md).

## CI

On the self-hosted Windows runner labelled `sfxt` (`scripts/ci/setup-runner.ps1`):

- `ci.yml`: every push to `main` and `nightly` builds and packs.
- `nightly.yml`: the `nightly` branch as `<version>-nightly.<date>.<commit>`, published as the prerelease `nightly` here
  and in FRaccie/SFXT-Ember (secret `PUBLIC_RELEASES_TOKEN`, a token that can write only there).
- `release.yml`: a tag `v<version>` drafts a release in FRaccie/SFXT-Ember.

## Credits

Builds on SF4 Ember Netplay's Ember library (MIT). Third-party components in `THIRD_PARTY_NOTICES.md`.

## License

MIT, see `LICENSE`. Not affiliated with CAPCOM or Bandai Namco.
