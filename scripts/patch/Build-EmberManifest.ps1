param(
    [string]$Census = 'D:\sfxt-re\tmp\ember-patch\census',   # steam.csv, cp12.csv, fix11.csv from Get-SfxtInventory
    [string]$Out = (Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) 'patch\manifest.json')
)
# Writes patch\manifest.json, the Ember SFxT Patch E1 manifest: the target is the Community Fix v1.1 /
# PC Complete Edition v1.1 data (fix11), the sources the players start from are the Steam install (steam) and
# Community patch 1.2 on top of it (cp12). Hashes and paths only: no game bytes go into the manifest.
#   scripts\patch\Build-EmberManifest.ps1 [-Census <folder of census CSVs>]
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'EmberPatch.psm1') -Force

$inv = @{
    steam = Import-Csv (Join-Path $Census 'steam.csv')
    cp12  = @{ over = 'steam'; rows = Import-Csv (Join-Path $Census 'cp12.csv') }
    fix11 = Import-Csv (Join-Path $Census 'fix11.csv')
}
$header = [ordered]@{
    format      = 1
    id          = 'ember-sfxt-patch'
    version     = 'E1'
    title       = 'Ember SFxT Patch E1: the Community Fix v1.1 (PC Complete Edition v1.1) gameplay data'
    target      = 'fix11'
    sources     = @(
        [ordered]@{ id = 'steam'; title = 'Steam install (app 209120, Steamworks build since May 2025)' }
        [ordered]@{ id = 'cp12'; title = 'Community Mod Patch 1.2 (Carlmundo, 2016) on top of the Steam data' }
        [ordered]@{ id = 'fix11'; title = 'Community Fix v1.1 / PC Complete Edition v1.1 (PsychoblueSFxT, Sokiee, 2026)' }
    )
    # SFTK.exe identities. build = the sidecar's Build table entry (src/sfxt/System.cxx); the exe is never replaced.
    executables = @(
        [ordered]@{ sha256 = 'e1b987b6bae045a3b491bcff3c0049c6e66253fb31e9ec619a59bf419c05823c'; size = 14512672; name = 'Steam SFTK.exe (SteamStub 3.1)'; build = 'Steam'; supported = $true }
        [ordered]@{ sha256 = 'a192450db09482927178f564463f07af1834c1e425808e07313197245be144ed'; size = 14512720; name = 'Steam SFTK.exe, Steamless, ASLR off (SFTK.dbg.exe)'; build = 'Steam'; supported = $true }
        [ordered]@{ sha256 = '662b50cdb0b65b063b6d52b759345ae93ebd3c5805c5551b8efb7a5840c1ca7a'; size = 14512720; name = 'Steam SFTK.exe, Steamless'; build = 'Steam'; supported = $true }
        [ordered]@{ sha256 = 'a0e38988b2997c84f05b87564611bbd75a1ce3ddf764c4b8595de3d0f638fb7a'; size = 14512720; name = 'Steam SFTK.exe, Steamless + startup gate patch (SFTK.ember.exe)'; build = 'Steam'; supported = $true }
        [ordered]@{ sha256 = '13d700930fc09cea337be979dcbf43d65653cb6750eb393d00c05a855b53e560'; size = 14295096; name = 'GFWL retail 1.4 SFTK.exe (title version 0x10000482; Community patch 1.2, Fix v1.1 before XLLN)'; build = 'Community Fix v1.1'; supported = $true }
        [ordered]@{ sha256 = 'fc1d96046498aa8673ce2f9a5b88ed1a279a88288adcaa6ffac8278479a37fba'; size = 14295096; name = 'Community Fix v1.1 SFTK.exe (1.4 + XLLN quick patch: multi-instance, spectator round 2)'; build = 'Community Fix v1.1'; supported = $true }
        [ordered]@{ sha256 = 'cfd1fe8805e323456cd4914a84ecde7a76e54bfa07a095bba109b5ba2744ee96'; size = 13892968; name = 'GFWL retail 1.0.0.0 SFTK.exe (2012, before v2013)'; build = $null; supported = $false }
    )
    # Opt-in exe deltas (SfxtPatch.exe exe-patch): from a known exe to another, with a backup and a verified
    # restore. The delta holds only the community's changed bytes (2 bytes here), never the exe.
    exePatches  = @(
        [ordered]@{ from = '13d700930fc09cea337be979dcbf43d65653cb6750eb393d00c05a855b53e560'; to = 'fc1d96046498aa8673ce2f9a5b88ed1a279a88288adcaa6ffac8278479a37fba'
            delta = 'deltas/SFTK.exe.13d70093-fc1d9604.edl'; purpose = 'XLLN quick patch bytes: allow multiple instances (0x16BA59 75->EB), spectator input frames from round 2 (0x42249D 74->EB)' }
    )
}
$m = New-EmberManifest -Inventories $inv -Target 'fix11' -Header $header
# Data deltas (patch\deltas, made by New-EmberDeltas.ps1) against the player's own Steam file: only copy ops
# of the player's bytes, or the community's own edits, never game content.
$deltas = @{
    'resource\CMN\boot\game\const.lua' = @{ file = 'deltas/resource.CMN.boot.game.const.lua.edl'; basePath = $null }
    'patch\CMN\boot\game\const00.lua'  = @{ file = 'deltas/patch.CMN.boot.game.const00.lua.edl'; basePath = 'patch\CMN\boot\game\const.lua' }
}
$steamRows = @{}
foreach ($row in $inv.steam) { $steamRows[(ConvertTo-SfxtKey $row.path)] = $row }
foreach ($f in $m.files) {
    $d = $deltas[$f.path]
    if (-not $d) { continue }
    $base = $steamRows[(ConvertTo-SfxtKey $(if ($d.basePath) { $d.basePath } else { $f.path }))]
    $f.delta = [ordered]@{ base = $base.sha256; file = $d.file }
    if ($d.basePath) { $f.delta.basePath = $d.basePath }
}
Write-EmberManifest -Manifest $m -Path $Out
$files = @($m.files)
$byClass = $files | Group-Object { $_['class'] } | ForEach-Object { "$($_.Name) $($_.Count)" }
Write-Host "$($files.Count) files ($($byClass -join ', ')) -> $Out"
