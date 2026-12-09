# SFxT Ember's updates (as built, 2026-12-08)

Kate: "work on adding the update functionality that sf4 ember has into sfxt". SFxT Ember checks for updates and installs
them as SF4 Ember does, with the same policy and the same windows: the launch check, News, the update prompt, Update now,
Skip and Later in the game, then the Updates window and Updater.exe. All of the machinery is the Ember library's
(`src/launcher/update`, `src/platform/ApplicationServices`, `src/ui/RecoverySurface`, `src/launcher/updater.cxx`); this
document is what SFxT Ember gives it and why. The library is unchanged.

## The flow

1. **The check.** The game's runtime (the library's, already in the sidecar) runs the launch check on Home and fills
   News. It reads the releases of `Ember-Netplay-Org/SFXT-Ember-Netplay` (`SfxtProduct.cxx` `stableRepo`), the repository
   every SFxT Ember beta is published to (the release kit's `deploy.ps1`). A release's package is its asset named
   `sfxt-ember-<version>.zip` (`releaseZipPrefix`), and its SHA-256 is the asset's GitHub `digest`; a release without a
   digest is never offered. The repository's rolling `nightly` release has no version tag and is never offered.
2. **The channel.** A player starts on the channel of the version installed (`ResolveUpdateChannel`): `1.0.0-beta.<n>`
   is Beta, which reads the repository above and takes its pre-releases (every SFxT Ember release so far is one); a
   finished `1.0.0` would start Stable, which skips pre-releases. `beta.10` sorts after `beta.9`. There is no Nightly
   line: `nightlyRepo` is empty, so that channel asks nothing and offers nothing.
3. **The prompt.** Update now, Skip and Later are the library's policy (`UpdatePolicy`), stored in SFxT Ember's own
   settings.
4. **Update now.** `ApplicationServices::UpdateNow` starts `sfxt-ember-launcher.exe --updates --locale <tag>
   --install-offer <channel> <tag> <sha256> --wait-pid <game>` from the package folder and closes the game.
5. **The Updates window.** SFxT's launcher reads those options (`src/ember/SfxtLauncherUpdates.hxx` `ReadOption`), waits
   for the game and then for the launcher that started it (which lingers up to 15 s for its last desync report look,
   `kLastReportsWait`), and opens the library's Updates window (`RunRecovery` with `updates` and `canStart`) in SFxT
   Ember's theme and words. The window checks again, downloads, verifies the digest, extracts, validates the package by
   the updater's rules and hands it to Updater.exe, started from a copy in `%TEMP%`.
6. **Updater.exe** (the library's `ember_updater` with SFxT Ember's product and package inventory) waits for the
   launcher to end, installs the staged package transactionally (backups in `.ember-update-backups`, the journal in the
   package folder), and starts the launcher with no options, so the next start is the new version's. A failed install
   starts it with `--updates --update-error`, and the Updates window says so, with the update log's real place
   (`%TEMP%\sfxt-ember-update.log`; under Wine its Linux path too).
7. **An update that stopped part way** (the journal is still there) goes to Updater.exe before any start
   (`FinishInterruptedUpdate`, after the game claim): it finishes or undoes it and starts the launcher again. If
   Updater.exe cannot start, the Updates window opens and no game starts on half-replaced files.

Updater.exe started by itself (no options) starts the launcher with `--updates`: a player can open the Updates window
that way. Start in the window goes on to an ordinary start.

## Decisions

- **The `--updates` handoff goes to SFxT's own launcher**, not to the library's launcher program. The library's
  `ember_launcher` is SF4 Ember's launcher (its game, its steps, CLI11); SFxT's launcher is its own program
  (`src/sfxt/Launcher.cxx`). The download, verification and install hand-off live only in the Updates window
  (`ui/RecoverySurface`), and Updater.exe only installs a folder it is given, so the launcher that receives
  `--updates` has to open that window. SFxT's launcher already draws the library's GameMenu with its RecoveryController,
  so the window is one more library unit in `sfxt_launcher_window`, and the launcher reads the library's options with
  their library meanings. Nothing in the library or in the game's side changed.
- **The window opens before the game claim.** The game that asked is still closing, and Start goes through the ordinary
  start (claim, folder, save, patch) afterwards.
- **The update words are SFxT Ember's** (`SfxtLocale.inc`): the shared English names SF4, Ultra Street Fighter IV,
  `Launcher.exe`, `Sidecar.dll` and `sf4-netplay-update.log`. The overlay's English stands in every language that has
  no SFxT text of its own (the library's `LayerProductOverlays`). The library's `WithUpdateLogLocation` knows SF4's log
  name only, so the launcher replaces SFxT's own in its failure text (`InstallFailed`); the game's
  `update.download_failed` names `%TEMP%\sfxt-ember-update.log` as written.
- **The package inventory** (`src/ember/PackageInventory.inc`) lists what `scripts/package.ps1` stages, one by one,
  except what a pattern allows: the library's button prompts and flags (`assets\input\<name>.png`,
  `assets\flags\<name>.png|.json`) and the costumes' own pictures (`assets\looks\<CODE>-<1..3>.png` and `.cut.png`,
  `SfxtPackageFiles.cxx`, by `SfxtLookStamp` `KeyOfStem`), which is the library's game-defined seam
  `selection::IsSelectionAssetPath`. A custom colour's picture (`-c<slot>-<ids>`) is made on the player's PC and never a
  package's. What the launcher and the game write into the folder (`SfxtSidecar.run.dll`, `sfxt.env`, `patch\overlay`,
  `dlc`, `SFxTEmber\`) is in no manifest, so the updater never touches it. The build names the inventory to the library
  (`EMBER_PACKAGE_INVENTORY`, `CMakeLists.txt`); the package carries it too, because an installed updater reads a newer
  package's own list for the files that package adds.
- **Updater.exe's libraries.** Updater.exe imports Windows' own DLLs and the Visual C++ runtime (`MSVCP140.dll`,
  `VCRUNTIME140.dll`), nothing of vcpkg's (checked with `llvm-readobj --coff-imports`). A PC without the x86 runtime
  installed has it only in the package, and Updater.exe runs from a copy in `%TEMP%`, so it finds the runtime along
  PATH: the launcher puts its folder first on the PATH of everything it starts (it did so for the game already; it now
  does so before the Updates window), as SF4 Ember's launcher does (`install::ConfigureDllSearch`).
- **The icon** is one resource, `src/sfxt/Icon.rc`, number 101 (the number the library's windows load), in the launcher
  and Updater.exe. Updater.exe's version resource is `sfxt_version_resource`'s, as xlive.dll's and the sidecar's.

## Publishing

- **What a package holds now:** `Updater.exe` and `PackageInventory.inc`, beside what it held. Both are in `$layout`
  (`scripts/package.ps1`) and in the inventory.
- **`scripts/package.ps1` refuses a package the updater would refuse:** after writing `MANIFEST.txt` it runs
  `sfxt_package_check --validate` (the updater's own rules, a program of this build) on the folder, then the library's
  `scripts/test-updater-download-validation.ps1` on the zip (the updater's extractor, then its rules, plus the library's
  refusal fixtures). Off Windows both run under the build's test emulator (`SFXT_TEST_EMULATOR`). `scripts/build.ps1`'s
  receipt hashes `sfxt/Updater.exe` and `sfxt_package_check.exe` with the other binaries; `scripts/symbols.ps1` gives
  Updater.exe symbols.
- **The release itself does not change.** `deploy.ps1` already makes a GitHub pre-release `v<version>` in
  `Ember-Netplay-Org/SFXT-Ember-Netplay` with `sfxt-ember-<version>.zip` and the SHA256SUMS file; GitHub gives every
  asset its digest. The tag must stay `v<x.y.z>[-beta.<n>]` and the zip's name `sfxt-ember-<version>.zip`, or the check
  finds nothing.

## What is proven, and what is not

Proven before publishing (2026-12-08, the laptop's cross build under Wine; `notes\sfxt\UPDATER-PROGRESS.md`):

- the tests: `SfxtUpdates` (the repository and channel, a release list as the check reads it, the launcher's update
  options as the game writes them, the package files allowed, the update words in five languages) with the rest of
  SFxT's suite, and the library's updater tests that run under Wine (`EmberUpdate`, `UpdatePolicy`, `UpdaterRun`) at
  the library commit SFxT builds on;
- `scripts/package.ps1` on a real build: the folder passes the updater's rules, and the zip passes the library's
  download check (extractor and rules) with its refusal fixtures;
- Updater.exe, run from a copy outside the install with the install's folder on PATH, installs a next package over an
  installed one: the changed file replaced, the new file its own inventory declares installed, the dropped file
  removed, the manifest and inventory the next version's, no journal left, and the player's files (`SFxTEmber\`,
  `sfxt.env`, `SfxtSidecar.run.dll`, `patch\overlay`, `dlc`, a custom colour's picture) untouched. A package with a
  file no inventory names is refused.

Not proven:

- **Beta 19 players update by hand once.** Beta 19's game has the check and the prompt but an empty repository, and its
  package has no Updater.exe; only a player already on an updater build (Beta 20 on) is offered the next one. The first
  in-game update anyone sees is Beta 20 to Beta 21.
- **No update has run end to end against GitHub**, from the prompt through the download to the restart: that needs a
  published release newer than the installed one.
- **The Updates window has not been seen** (no shot: SFxT has no render pipeline for the library's window, and the
  laptop's display was another job's), nor has Updater.exe's restart of the launcher run (the proof used `-NoRestart`).
- **The library's `windows_host` updater tests** (`PackageInstaller`'s recovery fixtures, `UpdaterDownloadValidation`
  under Windows PowerShell) need Windows itself and did not run: no Windows PC was free. This work changes nothing in
  the library. The download check's script did run, under pwsh, on SFxT's zip with SFxT's validator
  (`scripts/package.ps1`).
- **The runtime on PATH is unproven on a PC without the Visual C++ runtime**: Wine has its own, so the Wine run finds
  it either way.
