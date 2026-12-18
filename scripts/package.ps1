# Packages SFxT Ember for its beta group, locally: a folder and a zip under -OutDir (D:\sfxt-playtest\out by default, never the C:
# drive), with the zip's .sha256 beside it. Nothing is published, uploaded or sent.
#
#   pwsh scripts/package.ps1 -BuildDir <scripts/build.ps1's tree> -HelperDir <scripts/build-helper.ps1's tree>
#       -RuntimeDir <folder with the x86 vcruntime140.dll and msvcp140.dll> [-OutDir <folder>]
#
# Runs on the PC that built (the laptop's pwsh does) or on any PC the build tree is copied to whole. It refuses a build that:
#   - has no receipt, did not pass its tests, or was configured with the lab switch (SFXT_LAB: the rollback lab and the
#     test bot in the sidecar are for developers);
#   - was configured from another checkout, or whose checkout or library checkout moved or changed since (the library's
#     Get-SourceFingerprint, fresh), or whose binaries no longer have the receipt's hashes.
# The package holds none of the game's files: every staged file's hash is checked against the patch manifest's list of
# the game's files. It is checked by the updater's own rules too, as Updater.exe and the update check will judge it
# (sfxt_package_check, src/ember/PackageInventory.inc), the folder and then the zip (the library's
# scripts/test-updater-download-validation.ps1: the updater's extractor, then its rules), so a release a player's
# updater would refuse is never made (docs/design/SFXT_UPDATER.md).
#
# The package folder (the one list of what is in it is $layout below, and the updater's is src/ember/PackageInventory.inc):
#   sfxt-ember-launcher.exe   starts the game (--game <folder>) with the sidecar in it; nothing is put in the game's folder
#   Updater.exe               installs an update the launcher's Updates window downloaded and verified
#   SfxtSidecar.dll xlive.dll sf4-net.exe   the sidecar, Ember's offline xlive.dll, Ember's network helper (x64)
#   GGPO.dll fmt.dll spdlog.dll zlib1.dll   the build's own libraries; vcruntime140.dll msvcp140.dll: the Visual C++ runtime, app-local
#   patch\   the Ember SFxT Patch's manifest and deltas (the launcher lines the game data up with it)
#   assets\ notices\ README.txt BETA_NOTES.txt LICENSE.txt THIRD_PARTY_NOTICES.txt
#   linux\    install-linux.sh, steam-shortcut.py and install-sfxt-ember.desktop, for a zip extracted on Linux
#   PackageInventory.inc   the updater's list of this package's files, which a player's updater reads from a newer package
#   build-provenance.json BUILD_INFO.txt MANIFEST.txt   the receipt of this package
param(
	[Parameter(Mandatory)][string]$BuildDir,
	[Parameter(Mandatory)][string]$HelperDir,
	[Parameter(Mandatory)][string]$RuntimeDir,
	[string]$OutDir = 'D:\sfxt-playtest\out'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Off
$repo = (Resolve-Path -LiteralPath (Split-Path -Parent $PSScriptRoot)).Path
$BuildDir = (Resolve-Path -LiteralPath $BuildDir).Path
$HelperDir = (Resolve-Path -LiteralPath $HelperDir).Path
$RuntimeDir = (Resolve-Path -LiteralPath $RuntimeDir).Path

if ($IsWindows -and [IO.Path]::GetPathRoot([IO.Path]::GetFullPath($OutDir)) -ieq 'C:\') { throw "Package output stays off the C: drive; got $OutDir" }
if ($IsWindows -and (Get-PSDrive C).Free / 1GB -lt 100) { throw 'C: has less than 100 GB free; stopping' }

# The build's receipt (scripts/build.ps1), checked against the checkouts as they are now.
$receiptPath = Join-Path $BuildDir 'build-provenance.json'
if (!(Test-Path -LiteralPath $receiptPath)) { throw "No build receipt in $BuildDir; build with scripts/build.ps1" }
$receipt = Get-Content -LiteralPath $receiptPath -Raw | ConvertFrom-Json
$emberRoot = $receipt.emberRoot
. (Join-Path $emberRoot 'scripts/BuildProvenance.ps1')
. (Join-Path $emberRoot 'scripts/PackageFiles.ps1')
$cache = Get-Content -LiteralPath (Join-Path $BuildDir 'CMakeCache.txt')
function Get-CacheValue([string]$Name) { ($cache | Where-Object { $_ -match "^${Name}:[A-Z]+=(.*)$" } | Select-Object -First 1) -replace '^[^=]+=', '' }
Assert-CMakeSource $repo $BuildDir
if ([IO.Path]::GetFullPath((Get-CacheValue 'SFXT_EMBER_ROOT')) -ne [IO.Path]::GetFullPath($emberRoot)) { throw 'The build tree was configured with another library checkout than its receipt names' }
if ($receipt.sourceRoot -ne $repo -or $receipt.buildRoot -ne $BuildDir) { throw 'Build receipt path mismatch' }
if (!$receipt.testsPassed) { throw 'The build has no passing tests; build with scripts/build.ps1 without -SkipTests' }
if ((Get-CacheValue 'SFXT_LAB') -ne 'OFF') { throw 'This build has the lab switch on (SFXT_LAB); a package needs the player build' }
if ($receipt.sourceRevision -ne (& git -C $repo rev-parse HEAD)) { throw 'This checkout moved since the build; rebuild' }
if ($receipt.emberRevision -ne (& git -C $emberRoot rev-parse HEAD)) { throw 'The library checkout moved since the build; rebuild' }
if ($receipt.sourceFingerprint -ne (Get-SourceFingerprint $repo)) { throw 'SFxT Ember source changed since the build; rebuild' }
$emberFingerprint = Get-SourceFingerprint $emberRoot
if ($receipt.emberFingerprint -ne $emberFingerprint) { throw 'Ember library source changed since the build; rebuild' }
foreach ($binary in $receipt.binaries) {
	if ((Get-FileHash -LiteralPath (Join-Path $BuildDir $binary.path) -Algorithm SHA256).Hash -ne $binary.sha256) { throw "Built binary changed since the build: $($binary.path)" }
}
$helperPath = Join-Path $HelperDir 'sf4-net.exe'
if (!(Test-Path -LiteralPath $helperPath)) { throw "No sf4-net.exe in $HelperDir; build it with scripts/build-helper.ps1" }
if ((Get-Item -LiteralPath $helperPath).LastWriteTimeUtc -lt (Get-Item -LiteralPath (Join-Path $emberRoot 'rust/sf4-net/Cargo.toml')).LastWriteTimeUtc) {
	throw 'sf4-net.exe is older than the library checkout it should be built from; rebuild it with scripts/build-helper.ps1'
}

$version = $receipt.version
if ($version -notmatch '^\d+\.\d+\.\d+(-beta\.\d+)?$') { throw "The build's version '$version' is not <x.y.z>[-beta.<n>] (CMakeLists.txt SFXT_VERSION and SFXT_PRERELEASE); build without -VersionSuffix" }
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
$OutDir = (Resolve-Path -LiteralPath $OutDir).Path
$destination = Join-Path $OutDir "sfxt-ember-$version"
if ((Test-Path -LiteralPath $destination) -or (Test-Path -LiteralPath "$destination.zip")) { throw "Package destination already exists: $destination" }

# The one list of what the package holds: package path = source. A source is <root>:<path>; a path ending in /* is a whole
# folder. The libraries are the vcpkg packages' DLLs of this build (release packages only), the runtime is the folder given.
$installed = Join-Path (Get-CacheValue 'VCPKG_INSTALLED_DIR') (Get-CacheValue 'VCPKG_TARGET_TRIPLET')
$roots = @{ build = $BuildDir; helper = $HelperDir; vcpkg = $installed; runtime = $RuntimeDir; repo = $repo; ember = $emberRoot }
$layout = [ordered]@{
	'sfxt-ember-launcher.exe'  = 'build:sfxt/SfxtLauncher.exe'
	'Updater.exe'              = 'build:sfxt/Updater.exe'
	'SfxtSidecar.dll'          = 'build:sfxt/SfxtSidecar.dll'
	'xlive.dll'                = 'build:sfxt/xlive.dll'
	'sf4-net.exe'              = 'helper:sf4-net.exe'
	'GGPO.dll'                 = 'vcpkg:bin/GGPO.dll'
	'fmt.dll'                  = 'vcpkg:bin/fmt.dll'
	'spdlog.dll'               = 'vcpkg:bin/spdlog.dll'
	'zlib1.dll'                = 'vcpkg:bin/zlib1.dll'
	'vcruntime140.dll'         = 'runtime:vcruntime140.dll'
	'msvcp140.dll'             = 'runtime:msvcp140.dll'
	'patch/manifest.json'      = 'repo:patch/manifest.json'
	'patch/deltas'             = 'repo:patch/deltas/*'
	'assets'                   = 'build:sfxt/assets/*'
	'README.txt'               = 'repo:docs/PLAYER_README.txt'
	'BETA_NOTES.txt'           = 'repo:docs/BETA_NOTES.txt'
	'LICENSE.txt'              = 'repo:LICENSE'
	'linux/install-linux.sh'           = 'repo:scripts/linux/install-linux.sh'
	'linux/steam-shortcut.py'          = 'repo:scripts/linux/steam-shortcut.py'
	'linux/install-sfxt-ember.desktop' = 'repo:scripts/linux/install-sfxt-ember.desktop'
	'THIRD_PARTY_NOTICES.txt'  = 'repo:THIRD_PARTY_NOTICES.md'
	'notices/Ember-LICENSE.txt'        = 'ember:LICENSE'
	'notices/Ember-ATTRIBUTION.md'     = 'ember:ATTRIBUTION.md'
	'notices/Inter-OFL.txt'            = 'ember:src/ui/fonts/OFL.txt'
	'notices/NotoSansCJK-OFL.txt'      = 'ember:src/ui/fonts/NotoSansCJK-OFL.txt'
	'notices/Dear-ImGui-MIT.txt'       = 'ember:src/ui/backends/LICENSE.txt'
	'PackageInventory.inc'             = 'repo:src/ember/PackageInventory.inc'
}

New-Item -ItemType Directory -Path $destination | Out-Null
$staged = [Collections.Generic.List[string]]::new()
foreach ($target in $layout.Keys) {
	$root, $path = $layout[$target] -split ':', 2
	$from = Join-Path $roots[$root] ($path -replace '/\*$', '')
	if ($path.EndsWith('/*')) {
		if (!(Test-Path -LiteralPath $from -PathType Container)) { throw "Package folder missing: $from" }
		Copy-Item -LiteralPath $from -Destination (Join-Path $destination $target) -Recurse
	} else {
		if (!(Test-Path -LiteralPath $from -PathType Leaf)) { throw "Package file missing: $from" }
		New-Item -ItemType Directory -Path (Split-Path -Parent (Join-Path $destination $target)) -Force | Out-Null
		Copy-Item -LiteralPath $from -Destination (Join-Path $destination $target)
	}
}
# Dependency notices: the resolved packages' licences and the helper's crates (the library's script runs the cargo of
# the cargo home in use, CARGO_HOME).
$python = if ($IsWindows) { 'python' } else { 'python3' }
& $python -I (Join-Path $emberRoot 'scripts/collect-notices.py') --build-dir $BuildDir --output (Join-Path $destination 'notices/THIRD_PARTY_LICENSES.txt') `
	--product 'SFxT Ember' --native cli11 detours fmt ggpo imgui nlohmann-json sdl3 spdlog zlib | Out-Host
if ($LASTEXITCODE) { throw 'Dependency notice collection failed' }

# None of the game's files: the patch manifest names every one of them by hash.
$gameHashes = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
foreach ($match in [regex]::Matches((Get-Content -LiteralPath (Join-Path $repo 'patch/manifest.json') -Raw), '"sha256"\s*:\s*"([0-9a-fA-F]{64})"')) { [void]$gameHashes.Add($match.Groups[1].Value) }
foreach ($file in Get-ChildItem -LiteralPath $destination -File -Recurse) {
	if ($gameHashes.Contains((Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash)) { throw "$($file.FullName) is one of the game's files; a package holds none" }
}

# This package's receipt: the build's, with the helper, the runtime files and the package's own facts.
$helperBytes = Get-FileHash -LiteralPath $helperPath -Algorithm SHA256
$provenance = [ordered]@{}
foreach ($property in $receipt.PSObject.Properties) { $provenance[$property.Name] = $property.Value }
$provenance.helper = [ordered]@{ path = 'sf4-net.exe'; sha256 = $helperBytes.Hash; emberRevision = $receipt.emberRevision; emberFingerprint = $emberFingerprint }
$provenance.libraries = @(foreach ($name in 'GGPO.dll', 'fmt.dll', 'spdlog.dll', 'zlib1.dll', 'vcruntime140.dll', 'msvcp140.dll') {
	[ordered]@{ path = $name; sha256 = (Get-FileHash -LiteralPath (Join-Path $destination $name) -Algorithm SHA256).Hash }
})
$provenance.package = [ordered]@{ label = $version; packagedAt = (Get-Date).ToUniversalTime().ToString('o') }
$provenance | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $destination 'build-provenance.json') -Encoding UTF8
Set-Content -LiteralPath (Join-Path $destination 'BUILD_INFO.txt') -Encoding UTF8 -Value @(
	"SFxT Ember $version",
	"Source: SFxT Ember at $($receipt.sourceRevision), fingerprint $($receipt.sourceFingerprint)",
	"Ember library: $($receipt.emberRevision), fingerprint $($receipt.emberFingerprint)",
	"Build: $($receipt.config), $($receipt.toolchain.compiler), tests passed",
	'See build-provenance.json for every binary''s hash and MANIFEST.txt for every file''s.')
Write-HashManifest $destination 'MANIFEST.txt'

# The updater's own rules (sfxt_package_check, a Windows program of this build), on the folder and then on the zip (the
# library's download check: the updater's extractor, then its rules). Off Windows it runs under the build's test emulator
# (SFXT_TEST_EMULATOR, scripts/build.ps1) through a wrapper that hands it each path as Windows sees it there (Z: is /).
$packageCheck = Join-Path $BuildDir 'sfxt_package_check.exe'
$checkRoot = Join-Path ([IO.Path]::GetTempPath()) ('sfxt-package-check-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $checkRoot | Out-Null
try {
	if (!$IsWindows) {
		if (!$env:SFXT_TEST_EMULATOR) { throw 'Name the program that runs a Windows program (SFXT_TEST_EMULATOR), for the package check' }
		$wrapper = Join-Path $checkRoot 'sfxt_package_check'
		Set-Content -LiteralPath $wrapper -Encoding ascii -Value @(
			'#!/usr/bin/env bash',
			'args=(); for a in "$@"; do case "$a" in /*) a="Z:${a//\//\\}" ;; esac; args+=("$a"); done',
			"exec '$($env:SFXT_TEST_EMULATOR)' '$packageCheck' `"`${args[@]}`"")
		& chmod +x $wrapper
		$packageCheck = $wrapper
	}
	& $packageCheck --validate $destination
	if ($LASTEXITCODE) { throw "The package breaks the updater's rules (sfxt_package_check --validate, $LASTEXITCODE)" }

	# The zip, read back: every manifest line has its file in it, with the folder's name first and forward slashes.
	Compress-Archive -LiteralPath $destination -DestinationPath "$destination.zip"
	Add-Type -AssemblyName System.IO.Compression.FileSystem
	$archive = [IO.Compression.ZipFile]::OpenRead("$destination.zip")
	try {
		$names = @($archive.Entries | Where-Object { $_.Name } | ForEach-Object { $_.FullName -replace '\\', '/' })
		foreach ($line in Get-Content -LiteralPath (Join-Path $destination 'MANIFEST.txt')) {
			$relative = ($line -replace '^[0-9a-f]{64}  ', '') -replace '\\', '/'
			if ("sfxt-ember-$version/$relative" -notin $names) { throw "The zip lacks $relative" }
		}
	} finally { $archive.Dispose() }
	& (Join-Path $emberRoot 'scripts/test-updater-download-validation.ps1') -Validator $packageCheck -PackageZip "$destination.zip" | Out-Host
} finally { Remove-Item -LiteralPath $checkRoot -Recurse -Force }
$hash = Write-Sha256Sidecar "$destination.zip"
Write-Output "SFxT Ember package: $destination.zip ($hash)"
[pscustomobject]@{ zipPath = "$destination.zip"; folderPath = $destination; sha256 = $hash }
