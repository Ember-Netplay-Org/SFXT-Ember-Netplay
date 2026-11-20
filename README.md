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
| `ember/` | [SF4 Ember Netplay](https://github.com/FRaccie/SF4-Ember-Netplay) (submodule, branch `sfxt-host`): its UI library, build and dependencies |
| `installer/` | Inno Setup script |
| `scripts/` | Build, package, release; `ci/` for the runner |

## Build (Windows)

Needs Visual Studio 2022+ (C++ workload), vcpkg, and Rust.

```powershell
git submodule update --init
scripts\build.ps1 -Vcpkg C:\path\to\vcpkg   # out\sfxt\SfxtSidecar.dll, SfxtLauncher.exe; out\bridge\release\sfxt-bridge.exe
scripts\package.ps1 -Installer               # dist\sfxt-ember-<version>.zip, -setup.exe, -symbols.zip, SHA256SUMS
```

The version is `SFXT_VERSION` in `CMakeLists.txt`.

## Portable / drop-in

An option next to the launcher for a portable folder: `SFTK.exe` started by itself starts Ember, as XLiveLessNess did.
Ember's `xlive.dll` takes the place of XLiveLessNess's in the game folder (kept as `xlive.xlln.dll`, its
`XLiveLessNess\` folder left alone), an `ember.ini` beside it names the Ember folder
(`EmberDir=..\SFxT Ember`), and its `DllMain` points the exe's entry point at a stub that loads the sidecar before any
game code (`src/xlive/dll/DropIn.hxx`). `Install-DropIn.ps1` (in the zip; `scripts/portable/`) checks the game exe, the
release and the patch data, then sets it up or removes it. Guide: [docs/guides/PORTABLE.md](docs/guides/PORTABLE.md).

## CI

On the self-hosted Windows runner labelled `sfxt` (`scripts/ci/setup-runner.ps1`):

- `ci.yml`: every push to `main` and `nightly` builds and packs.
- `nightly.yml`: the `nightly` branch as `<version>-nightly.<date>.<commit>`, published as the prerelease `nightly` here
  and in FRaccie/SFXT-Ember (secret `PUBLIC_RELEASES_TOKEN`, a token that can write only there).
- `release.yml`: a tag `v<version>` drafts a release in FRaccie/SFXT-Ember.

The `ember` submodule is private: CI fetches it with a read-only deploy key (secret `EMBER_DEPLOY_KEY`).

## Credits

Builds on SF4 Ember Netplay and its UI (MIT, see `ember/LICENSE`). Third-party components in `THIRD_PARTY_NOTICES.md`.

## License

MIT, see `LICENSE`. Not affiliated with CAPCOM or Bandai Namco.
