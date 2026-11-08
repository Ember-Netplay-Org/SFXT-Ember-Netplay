param(
    [string]$Tool = (Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) 'out-patch\SfxtPatch.exe'),   # or out\sfxt\SfxtPatch.exe
    [string]$Stage,                       # a staging folder to add the patch to (scripts\package.ps1 passes its own); else a zip of its own
    [string]$Census = 'D:\sfxt-re\tmp\ember-patch\census'   # inventories of the reference installs, for the no-game-files check
)
# The shareable Ember SFxT Patch: SfxtPatch.exe, sfxt_patch.py, patch\manifest.json, patch\deltas\*.edl and
# PATCH_README.txt. No game file is in it: the check below hashes every file of the package (and the bytes each
# delta adds) against the census of every known install and refuses to pack if one matches or a delta adds
# more than the allowed community bytes.
#   scripts\patch\New-EmberPatchPackage.ps1                  -> dist\ember-sfxt-patch-E1.zip
#   scripts\patch\New-EmberPatchPackage.ps1 -Stage <folder>  (scripts\package.ps1: into the Ember zip)
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
Import-Module (Join-Path $PSScriptRoot 'EmberPatch.psm1') -Force
$m = Read-EmberManifest -Path "$root\patch\manifest.json"
$own = -not $Stage
if ($own) {
    $Stage = Join-Path $root "dist\ember-sfxt-patch-$($m.version)"
    if (Test-Path $Stage) { Remove-Item -Recurse -Force $Stage }
}
New-Item -ItemType Directory -Force "$Stage\patch\deltas" | Out-Null
if (-not (Test-Path $Tool)) { throw "build SfxtPatch.exe first (scripts\patch\Test-EmberPatchNative.ps1 or scripts\build.ps1): $Tool" }
Copy-Item $Tool "$Stage\SfxtPatch.exe"
Copy-Item "$PSScriptRoot\sfxt_patch.py" "$Stage\sfxt_patch.py"
Copy-Item "$root\patch\manifest.json" "$Stage\patch\manifest.json"
$referenced = @($m.exePatches | ForEach-Object delta) + @($m.files | Where-Object { $_.Contains('delta') } | ForEach-Object { $_.delta.file })
foreach ($d in $referenced | Select-Object -Unique) { Copy-Item "$root\patch\$d" "$Stage\patch\$d" }
Copy-Item "$root\docs\design\patch\PATCH_README.txt" "$Stage\PATCH_README.txt"

# No game files: no packaged file has the bytes of any file of a known install...
$known = [System.Collections.Generic.HashSet[string]]::new()
$csvs = @(Get-ChildItem $Census -Filter *.csv -ErrorAction SilentlyContinue | Where-Object Name -notlike 'diff-*')
if (-not $csvs) { Write-Warning "no census at ${Census}: the no-game-files check only covers the deltas" }
foreach ($csv in $csvs) { foreach ($row in Import-Csv $csv.FullName) { if ($row.sha256) { [void]$known.Add($row.sha256) } } }
$files = Get-ChildItem $Stage -Recurse -File
foreach ($f in $files) {
    if ($known.Contains((Get-SfxtFileHash $f.FullName))) { throw "refusing to pack: $($f.FullName) is a game file" }
}
# ...and each delta adds only the bytes allowed for it (the exe delta: the XLLN quick patch's 2 bytes).
$allowed = @{ 'SFTK.exe.13d70093-fc1d9604.edl' = 2 }
foreach ($f in Get-ChildItem "$Stage\patch\deltas" -Filter *.edl) {
    $bytes = [IO.File]::ReadAllBytes($f.FullName)
    $at = 84; $added = 0
    while ($bytes[$at] -ne 0) { if ($bytes[$at] -eq 1) { $at += 13 } else { $n = [BitConverter]::ToUInt32($bytes, $at + 1); $added += $n; $at += 5 + $n } }
    $limit = if ($allowed.ContainsKey($f.Name)) { $allowed[$f.Name] } else { 0 }
    if ($added -gt $limit) { throw "refusing to pack: $($f.Name) adds $added bytes (allowed $limit)" }
}
Write-Host "patch staged in $Stage ($($files.Count) files, none of them a game file)"
if ($own) {
    $zip = "$Stage.zip"
    Compress-Archive -Path "$Stage\*" -DestinationPath $zip -Force
    Write-Host "packed $zip"
}
