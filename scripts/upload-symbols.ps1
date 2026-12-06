#Requires -Version 7
# Uploads a release's Breakpad symbols to the report server's store, from the archive scripts/symbols.ps1 wrote beside
# the package (sfxt-ember-<label>-symbols.zip). The library's installer runs as the symbols user over ssh (prepare an
# upload folder, scp into it, commit under the store's lock, clean up); installing twice is harmless. Run it from a PC
# whose `ssh vps` works. Nothing is rebuilt and the build folder is not read.
#
#   pwsh scripts/upload-symbols.ps1 -EmberRoot <library checkout> -Label 1.0.0-beta.17 -OutDir <folder with the archive>
param(
	[string]$EmberRoot = $env:SFXT_EMBER_ROOT,
	[Parameter(Mandatory)][string]$Label,
	[Parameter(Mandatory)][string]$OutDir,
	[ValidateSet('stable', 'nightly')][string]$Channel = 'stable',
	[string]$Server = 'vps'
)
$ErrorActionPreference = 'Stop'
# Native exits are checked by Invoke-NightlyCommand.
$PSNativeCommandUseErrorActionPreference = $false
if (!$EmberRoot -or !(Test-Path -LiteralPath (Join-Path $EmberRoot 'scripts/SymbolPublication.ps1'))) {
	throw "Name the Ember library checkout with -EmberRoot or SFXT_EMBER_ROOT (got '$EmberRoot')"
}
. (Join-Path $EmberRoot 'scripts/BuildProvenance.ps1')
. (Join-Path $EmberRoot 'scripts/PackageFiles.ps1')
. (Join-Path $EmberRoot 'scripts/NightlyOperations.ps1')
$archive = Get-EmberSymbolArchivePath (Resolve-Path -LiteralPath $OutDir).Path $Label 'sfxt-ember'
if (!(Test-Path -LiteralPath $archive -PathType Leaf)) { throw "No symbol archive for $Label at $archive." }
# The archive's manifest holds every file's SHA-256; the archive itself is taken as it is now.
Publish-EmberSymbols (Get-NightlyArtifact $archive) $Channel $Label (Get-EmberSymbolInstaller $EmberRoot) $Server
