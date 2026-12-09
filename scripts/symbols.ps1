#Requires -Version 7
# Breakpad symbols for a packaged SFxT Ember release, so the report server (server/ember-reports in the Ember library)
# can name the frames of crash reports. Run it right after scripts/package.ps1, with the same build and helper trees:
#
#   pwsh scripts/symbols.ps1 -BuildDir <build> -HelperDir <helper> -PackageDir <package.ps1's folder> [-OutDir <folder>]
#
# It writes sfxt-ember-<version>-symbols.zip into -OutDir (beside the package's zip by default) and uploads nothing:
# scripts/upload-symbols.ps1 does that. The archive is the library's (SymbolPublication.ps1, as SF4 Ember keeps its
# own): the <debug file>/<DEBUGID>/<name>.sym store, symbols.json with every file's SHA-256 and this package's receipt,
# and the library's install-symbols.sh. The module list is the package's own files that ship with a PDB. Each is read
# from the build copy beside its PDB, which must be the packaged file byte for byte (the package receipt's hash).
# fmt.dll, spdlog.dll and zlib1.dll are built without PDBs and have no symbols to give; the Visual C++ runtime is
# Microsoft's.
# Mozilla dump_syms 2.3.9 must be on PATH (Linux; the laptop has it in ~/sf4/tools/cargo/bin) or in WSL Ubuntu.
param(
	[Parameter(Mandatory)][string]$BuildDir,
	[Parameter(Mandatory)][string]$HelperDir,
	[Parameter(Mandatory)][string]$PackageDir,
	[string]$OutDir
)
$ErrorActionPreference = 'Stop'
$BuildDir = (Resolve-Path -LiteralPath $BuildDir).Path
$HelperDir = (Resolve-Path -LiteralPath $HelperDir).Path
$PackageDir = (Resolve-Path -LiteralPath $PackageDir).Path
if (!$OutDir) { $OutDir = Split-Path -Parent $PackageDir }
$OutDir = (Resolve-Path -LiteralPath $OutDir).Path

$receipt = Get-Content -LiteralPath (Join-Path $PackageDir 'build-provenance.json') -Raw | ConvertFrom-Json
if (!$receipt.package.label) { throw "$PackageDir has no package receipt; run scripts/package.ps1 first" }
$label = [string]$receipt.package.label
. (Join-Path $receipt.emberRoot 'scripts/BuildProvenance.ps1')
. (Join-Path $receipt.emberRoot 'scripts/PackageFiles.ps1')
. (Join-Path $receipt.emberRoot 'scripts/NightlyOperations.ps1')
if ($receipt.buildRoot -ne $BuildDir) { throw "The package was built in $($receipt.buildRoot), not $BuildDir" }

# The package receipt's files by name: the build's binaries, the helper and the libraries.
$packaged = @($receipt.binaries) + @($receipt.helper) + @($receipt.libraries)

# The vcpkg packages' folder, as scripts/package.ps1 finds it.
$cache = Get-Content -LiteralPath (Join-Path $BuildDir 'CMakeCache.txt')
function Get-CacheValue([string]$Name) { ($cache | Where-Object { $_ -match "^${Name}:[A-Z]+=(.*)$" } | Select-Object -First 1) -replace '^[^=]+=', '' }
$vcpkg = Join-Path (Get-CacheValue 'VCPKG_INSTALLED_DIR') (Get-CacheValue 'VCPKG_TARGET_TRIPLET')

# Package name = where it was built, with its PDB beside it. GGPO's PDB sits in the vcpkg lib folder, so its pair is
# staged together; the others already have theirs beside them.
$pairs = [ordered]@{
	'sfxt/SfxtLauncher.exe' = @{ binary = Join-Path $BuildDir 'sfxt/SfxtLauncher.exe' }
	'sfxt/SfxtSidecar.dll'  = @{ binary = Join-Path $BuildDir 'sfxt/SfxtSidecar.dll' }
	'sfxt/xlive.dll'        = @{ binary = Join-Path $BuildDir 'sfxt/xlive.dll' }
	'sfxt/Updater.exe'      = @{ binary = Join-Path $BuildDir 'sfxt/Updater.exe' }
	'sf4-net.exe'           = @{ binary = Join-Path $HelperDir 'sf4-net-target/x86_64-pc-windows-msvc/release/sf4-net.exe' }
	'GGPO.dll'              = @{ binary = Join-Path $vcpkg 'bin/GGPO.dll'; pdb = Join-Path $vcpkg 'lib/GGPO.pdb' }
}
$staging = Join-Path ([IO.Path]::GetTempPath()) "sfxt-symbols-$([Guid]::NewGuid().ToString('N'))"
try {
	$sources = [ordered]@{}
	foreach ($name in $pairs.Keys) {
		$pair = $pairs[$name]
		if (!(Test-Path -LiteralPath $pair.binary -PathType Leaf)) { throw "No built $name at $($pair.binary)" }
		if ($pair.pdb) {
			if (!(Test-Path -LiteralPath $pair.pdb -PathType Leaf)) { throw "No PDB for $name at $($pair.pdb)" }
			$folder = Join-Path $staging ($name -replace '[\/]', '_')
			New-Item -ItemType Directory -Path $folder -Force | Out-Null
			Copy-Item -LiteralPath $pair.binary, $pair.pdb -Destination $folder
			$sources[$name] = Join-Path $folder (Split-Path -Leaf $pair.binary)
		} else { $sources[$name] = $pair.binary }
	}
	$symbols = New-EmberSymbolStore (Join-Path $BuildDir 'symbols') $sources $packaged (Get-EmberDumpSyms)
	$receipt | Add-Member -NotePropertyName symbols -NotePropertyValue $symbols
	$archive = Save-EmberSymbolArchive $receipt.emberRoot $receipt 'stable' $label $OutDir 'sfxt-ember' 'SfxtSidecar'
} finally { if (Test-Path -LiteralPath $staging) { Remove-Item -LiteralPath $staging -Recurse -Force } }
Write-Output "SFxT Ember symbols: $($archive.path) ($($archive.sha256)); $($symbols.modules.Count) modules, $($symbols.generator)"
$archive
