// SFxT Ember's package: the files a package must hold (REQUIRED), may hold (OPTIONAL) and no longer holds (OBSOLETE), in
// the Ember library's common/PackageInventory.inc form, as scripts/package.ps1 stages them ($layout there). The build names
// this file to the library (EMBER_PACKAGE_INVENTORY, CMakeLists.txt), so Updater.exe, the update check and
// sfxt_package_check validate SFxT Ember's packages by it; scripts/package.ps1 stages it too, so a later package's own
// list allows the files it adds (docs/design/SFXT_UPDATER.md).
// Allowed by name pattern and not listed one by one: Ember's button prompts and flags (assets\input\<name>.png,
// assets\flags\<name>.png|.json, the library's IsArtAssetPath) and the costumes' pictures (assets\looks\<fighter>-<n>.png
// and .cut.png, src/ember/SfxtPackageFiles.cxx).
// What the launcher and the game write into the folder (SfxtSidecar.run.dll, sfxt.env, patch\overlay, dlc, SFxTEmber\) is
// the player's: no package names it, and the updater never touches it.
SF4E_PACKAGE_REQUIRED("sfxt-ember-launcher.exe")
SF4E_PACKAGE_REQUIRED("Updater.exe")
SF4E_PACKAGE_REQUIRED("SfxtSidecar.dll")
SF4E_PACKAGE_REQUIRED("xlive.dll")
SF4E_PACKAGE_REQUIRED("sf4-net.exe")
SF4E_PACKAGE_REQUIRED("GGPO.dll")
SF4E_PACKAGE_REQUIRED("fmt.dll")
SF4E_PACKAGE_REQUIRED("spdlog.dll")
SF4E_PACKAGE_REQUIRED("zlib1.dll")
SF4E_PACKAGE_REQUIRED("vcruntime140.dll")
SF4E_PACKAGE_REQUIRED("msvcp140.dll")
SF4E_PACKAGE_REQUIRED("patch\\manifest.json")
SF4E_PACKAGE_REQUIRED("patch\\deltas\\patch.CMN.boot.game.const00.lua.edl")
SF4E_PACKAGE_REQUIRED("patch\\deltas\\resource.CMN.boot.game.const.lua.edl")
SF4E_PACKAGE_REQUIRED("assets\\brand\\sfxt-ember-menu-background.png")
SF4E_PACKAGE_REQUIRED("assets\\input\\License.txt")
SF4E_PACKAGE_OPTIONAL("assets\\input\\README.md")
SF4E_PACKAGE_REQUIRED("assets\\flags\\flags.png")
SF4E_PACKAGE_REQUIRED("assets\\flags\\flags.json")
SF4E_PACKAGE_REQUIRED("assets\\flags\\LICENSE")
SF4E_PACKAGE_OPTIONAL("assets\\flags\\README.md")
SF4E_PACKAGE_REQUIRED("assets\\looks\\crop.txt")
SF4E_PACKAGE_REQUIRED("assets\\looks\\stamp.txt")
SF4E_PACKAGE_REQUIRED("README.txt")
SF4E_PACKAGE_REQUIRED("BETA_NOTES.txt")
SF4E_PACKAGE_REQUIRED("LICENSE.txt")
// The Linux installer, for a zip extracted on Linux (docs/guides/LINUX.md): bash linux/install-linux.sh.
SF4E_PACKAGE_REQUIRED("linux\\install-linux.sh")
SF4E_PACKAGE_REQUIRED("linux\\steam-shortcut.py")
SF4E_PACKAGE_REQUIRED("linux\\install-sfxt-ember.desktop")
SF4E_PACKAGE_REQUIRED("THIRD_PARTY_NOTICES.txt")
SF4E_PACKAGE_REQUIRED("notices\\Ember-LICENSE.txt")
SF4E_PACKAGE_REQUIRED("notices\\Ember-ATTRIBUTION.md")
SF4E_PACKAGE_REQUIRED("notices\\Inter-OFL.txt")
SF4E_PACKAGE_REQUIRED("notices\\NotoSansCJK-OFL.txt")
SF4E_PACKAGE_REQUIRED("notices\\Dear-ImGui-MIT.txt")
SF4E_PACKAGE_REQUIRED("notices\\THIRD_PARTY_LICENSES.txt")
SF4E_PACKAGE_REQUIRED("PackageInventory.inc")
SF4E_PACKAGE_REQUIRED("MANIFEST.txt")
SF4E_PACKAGE_REQUIRED("BUILD_INFO.txt")
SF4E_PACKAGE_REQUIRED("build-provenance.json")
