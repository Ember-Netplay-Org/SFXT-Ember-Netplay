# SFxT Ember Netplay

Rollback netplay and rooms for **Street Fighter X Tekken** (PC, 32-bit), built on the game's own online mode: Ember's
`xlive.dll` answers the Games for Windows LIVE calls the native online flow makes, an injected sidecar replaces the
online battle's lockstep input exchange with GGPO rollback (over the game's own mementos), and `sfxt-bridge` carries it
all over Iroh (no port forwarding). The room UI is SF4 Ember's V2 look in SFxT red (today through SF4 Ember's shell;
being replaced by SFxT's own screens built for the native online flow, BUILD_PLAN "SFXT-SHELL"). Test builds only for
now; rooms of up to four players plus spectators: 1v1 with a winner-stays line, or 2v2 with four humans.

- **Builds**: the Steam `SFTK.exe` and the community Fix v1.1 build, each with its own address table (`Sfxt.hxx`). Both
  peers must run the same one.
- **Rooms**: host, join by code, or the public room list at `ember.fraccie.be/sfxt/` (`server/sfxt-rooms`).
- **Crash reports**: Sentry's native SDK (crashpad) to Bugsink.
- **Nightlies** expire 7 days after their build, by our server's clock; `ember.fraccie.be/sfxt/compatibility.json` lists
  the room builds the server still serves (`Expiry.cxx`).

Downloads for players: [FRaccie/SFXT-Ember](https://github.com/FRaccie/SFXT-Ember) (releases only, no code).
Player instructions: [docs/PLAYER_README.txt](docs/PLAYER_README.txt).

## Layout

| Path | What |
|---|---|
| `src/sfxt/` | Launcher, sidecar (GGPO, lobby hooks, room model and Ember UI glue), expiry and reports |
| `src/xlive/` | Ember's `xlive.dll`: all 114 GFWL ordinals, sessions, sockets, invites, EmberNet C API |
| `rust/sfxt-bridge/` | The Iroh bridge |
| `server/sfxt-rooms/` | The public room list service |
| `docs/design/SFXT_ONLINE.md` | The online design (plan: `docs/design/online/`, BUILD_PLAN.md §2 is binding) |
| `docs/design/online/ROOM_CONNECT_UX.md` | The player journey: Ember connects the room, the game plays the match |
| `src/ember/` | SFxT's adapter for the Ember library: the roster and the pick codec (`SfxtRoster`, `SfxtPick`) |
| `cmake/`, `tests/` | The build's modules (`sfxt_<NN>_<name>.cmake`) and SFxT's tests, one `.cmake` per area; what waits for the sidecar's re-base is parked in `CMakeLists.txt` |
| `installer/` | Inno Setup script |
| `scripts/` | Build, package, release; `ci/` for the runner |

## Build

A project of its own on the Ember library (the maintainer's checkout, branch `sfxt/lib`; `cmake/ember-library`), as SFV Ember
is. `scripts/build.ps1` names it with `-EmberRoot` (or `SFXT_EMBER_ROOT`), takes the packages from the manifest
`vcpkg.json` with the library's overlay ports and its x86 triplet, and builds for x86 only. Windows needs Visual Studio
2022+ (C++ workload) and vcpkg; the Linux build PC cross-compiles with clang-cl and runs the tests through Wine
([docs/guides/LAPTOP_BUILD.md](docs/guides/LAPTOP_BUILD.md)).

```powershell
scripts\build.ps1 -EmberRoot C:\path\to\ember-library -Vcpkg C:\path\to\vcpkg   # out\sfxt\SfxtLauncher.exe, SfxtPatch.exe, xlive.dll; then ctest
```

What builds now: `xlive.dll` (and its core), `SfxtLauncher.exe`, `SfxtPatch.exe`, the SFxT adapter and the tests that need
neither the sidecar nor the fork's UI. `SfxtSidecar.dll`, the room's UI lab and the tests that need them are parked until
the sidecar is re-based on the library (`CMakeLists.txt`, "Parked"); there is no Rust bridge in the build. `scripts/package.ps1`,
`scripts/test.ps1` and the CI workflows still assume the old layout and the sidecar. The version is `SFXT_VERSION` in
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
