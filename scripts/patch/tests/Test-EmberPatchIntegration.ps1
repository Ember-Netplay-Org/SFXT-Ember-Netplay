param(
    [string]$Steam = 'D:\SteamLibrary\steamapps\common\Street Fighter X Tekken',
    [string]$Cp12 = 'D:\sfxt-re\extract\community-patch-1.2\app',
    [string]$Fix = 'D:\GAMES\Street Fighter X Tekken PC Fix v1.1\Street Fighter X Tekken',
    [string]$Work = 'D:\sfxt-re\tmp\ember-patch\it',
    [string]$Tool = (Join-Path (Split-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -Parent) 'out-patch\SfxtPatch.exe'),
    [switch]$Keep    # keep the copies for another run
)
# Integration test of the Ember SFxT Patch against copies of the local installs (the installs themselves are
# only read): Steam, Community patch 1.2 on Steam, and Community Fix v1.1. Each copy holds SFTK.exe and every
# file the manifest names (plus the player-side files its copy/delta recipes read). Checks:
#   detection of each version; the overlay built from the player's own files and the committed deltas alone;
#   then with the Fix v1.1 copy as the reference; every target file lined up by hash (SfxtPatch verify and
#   sfxt_patch.py verify); one netplay fingerprint for all three; the opt-in exe delta and its restore
#   (C++ and Python); and no copy's files changed by any of it.
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -Parent
$package = Join-Path $Work 'package'   # a copy: build --reference remembers the reference in <package>\reference.txt
$py = Join-Path $root 'scripts\patch\sfxt_patch.py'
Import-Module (Join-Path $root 'scripts\patch\EmberPatch.psm1') -Force
$m = Read-EmberManifest -Path (Join-Path $root 'patch\manifest.json')
$results = [System.Collections.Generic.List[object]]::new()
function Check([string]$Name, [bool]$Ok, [string]$Detail = '') {
    $results.Add([pscustomobject]@{ check = $Name; ok = $Ok; detail = $Detail })
    Write-Host ("{0} {1}{2}" -f $(if ($Ok) { 'PASS' } else { 'FAIL' }), $Name, $(if ($Detail) { " - $Detail" } else { '' }))
}
function Tool { $out = & $Tool @args 2>&1; [pscustomobject]@{ code = $LASTEXITCODE; text = ($out -join "`n") } }
function Py { $out = & python $py @args 2>&1; [pscustomobject]@{ code = $LASTEXITCODE; text = ($out -join "`n") } }
function Snapshot([string]$Dir) {
    $h = @{}
    foreach ($f in Get-ChildItem -LiteralPath $Dir -Recurse -File) { $h[$f.FullName.Substring($Dir.Length)] = "$($f.Length):$($f.LastWriteTimeUtc.Ticks)" }
    $h
}
function Same($A, $B) { $A.Count -eq $B.Count -and -not ($A.Keys | Where-Object { $B[$_] -ne $A[$_] }) }

# The paths a copy needs: the manifest's files and the player-side files its recipes read.
$need = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
foreach ($f in $m.files) {
    [void]$need.Add($f.path)
    if ($f.Contains('copy')) { foreach ($c in $f.copy) { [void]$need.Add($c.path) } }
    if ($f.Contains('delta') -and $f.delta.Contains('basePath')) { [void]$need.Add($f.delta.basePath) }
}
[void]$need.Add('SFTK.exe')
function Copy-Subset([string]$From, [string]$To) {
    foreach ($p in $need) {
        $src = Join-Path $From $p
        if (-not (Test-Path -LiteralPath $src -PathType Leaf)) { continue }
        $dest = Join-Path $To $p
        New-Item -ItemType Directory -Force (Split-Path $dest -Parent) | Out-Null
        Copy-Item -LiteralPath $src -Destination $dest
    }
}

if (Test-Path $Work) { Remove-Item -Recurse -Force $Work }
New-Item -ItemType Directory -Force $Work | Out-Null
Copy-Item -Recurse (Join-Path $root 'patch') $package
$games = [ordered]@{ steam = "$Work\games\steam\Street Fighter X Tekken"; cp12 = "$Work\games\cp12\Street Fighter X Tekken"; fix11 = "$Work\games\fix11\Street Fighter X Tekken" }
Write-Host '== copies'
Copy-Subset $Steam $games.steam
Copy-Subset $Steam $games.cp12
Get-ChildItem -LiteralPath $Cp12 -Recurse -File | ForEach-Object {   # Community patch 1.2 on top of the Steam data
    $dest = Join-Path $games.cp12 $_.FullName.Substring($Cp12.Length + 1)
    New-Item -ItemType Directory -Force (Split-Path $dest -Parent) | Out-Null
    Copy-Item -LiteralPath $_.FullName -Destination $dest -Force
}
Copy-Subset $Fix $games.fix11
$before = @{}
foreach ($k in $games.Keys) { $before[$k] = Snapshot $games[$k] }
$sources = @{}
foreach ($k in 'steam', 'fix11') { $sources[$k] = @{ exe = (Get-SfxtFileHash "$(if ($k -eq 'steam') { $Steam } else { $Fix })\SFTK.exe") } }

Write-Host '== detection'
$want = @{ steam = @('steam', 'Steam'); cp12 = @('cp12', 'Community Fix v1.1'); fix11 = @('fix11', 'Community Fix v1.1') }
foreach ($k in $games.Keys) {
    $d = (Tool detect --game $games[$k] --package $package --overlay "$Work\none" --json).text | ConvertFrom-Json
    Check "detect $k" ($d.data -eq $want[$k][0] -and $d.build -eq $want[$k][1]) "data $($d.data), build $($d.build), $($d.linedUp)/$($d.files)"
    $p = (Py detect --game $games[$k] --package $package --overlay "$Work\none" --json).text | ConvertFrom-Json
    Check "detect $k (python)" ($p.data -eq $d.data -and $p.linedUp -eq $d.linedUp -and $p.build -eq $d.build) "data $($p.data), $($p.linedUp)/$($p.files)"
}

Write-Host '== overlays'
$prints = @{}
$prints.fix11 = (Tool fingerprint --game $games.fix11 --package $package --overlay "$Work\none").text
foreach ($k in 'steam', 'cp12') {
    $ov = "$Work\overlays\$k"
    $r = Tool build --game $games[$k] --overlay $ov --package $package
    $own = $r.text -match 'patched (\d+)' | Out-Null; $patched = [int]$Matches[1]
    $r.text -match 'copied (\d+)' | Out-Null; $copied = [int]$Matches[1]
    $r.text -match 'missing (\d+)' | Out-Null; $missing = [int]$Matches[1]
    Check "own files only, $k" ($patched -ge 1 -and $copied -ge 1 -and $missing -gt 0) "copied $copied, patched $patched, still missing $missing (new content)"
    $r = Tool build --game $games[$k] --overlay $ov --package $package --reference $games.fix11
    Remove-Item "$package\reference.txt"
    $r.text -match 'missing (\d+)' | Out-Null
    Check "with reference, $k" ([int]$Matches[1] -eq 0) ($r.text -split "`n" | Where-Object { $_ -like 'overlay *' })
    $v = Tool verify --game $games[$k] --overlay $ov --package $package
    Check "verify by hash, $k" ($v.code -eq 0 -or ($v.text -match 'ready')) (($v.text -split "`n" | Where-Object { $_ -like 'patch *' }) -join '')
    $pv = Py verify --game $games[$k] --overlay $ov --package $package
    Check "verify by hash, $k (python)" ($pv.text -match 'ready') (($pv.text -split "`n" | Where-Object { $_ -like 'patch *' }) -join '')
    $prints[$k] = (Tool fingerprint --game $games[$k] --overlay $ov --package $package).text
    Check "fingerprint $k = fix11" ($prints[$k] -eq $prints.fix11) $prints[$k]
}
$bare = (Tool fingerprint --game $games.steam --overlay "$Work\none" --package $package).text
Check 'fingerprint of unpatched steam differs' ($bare -ne $prints.fix11) $bare
# The Python builder makes the same overlay (Steam copy, reference = the Fix v1.1 copy); checked by the C++ verify.
$pyOv = "$Work\overlays\steam-python"
$pb = Py build --game $games.steam --overlay $pyOv --package $package --reference $games.fix11
Remove-Item "$package\reference.txt"
$v = Tool verify --game $games.steam --overlay $pyOv --package $package
Check 'python-built overlay verifies in SfxtPatch' ($v.text -match 'ready') (($pb.text -split "`n" | Where-Object { $_ -like 'overlay *' }) -join '')
$r = Tool build --game $games.fix11 --overlay "$Work\overlays\fix11" --package $package
$r.text -match 'game has (\d+)' | Out-Null
Check 'fix11 needs no overlay' ($r.text -match 'copied 0, patched 0, from reference 0, missing 0') ($r.text -split "`n" | Where-Object { $_ -like 'overlay *' })
$r = Tool build --game $games.steam --overlay "$($games.steam)\ember-overlay" --package $package
Check 'an overlay inside the game folder is refused' ($r.text -match 'refused' -and -not (Test-Path "$($games.steam)\ember-overlay\overlay.txt"))

Write-Host '== exe delta (opt-in)'
$exe = "$($games.cp12)\SFTK.exe"
$orig = Get-SfxtFileHash $exe
foreach ($impl in 'C++', 'python') {
    $r = if ($impl -eq 'C++') { Tool exe-patch --game $games.cp12 --package $package } else { Py exe-patch --game $games.cp12 --package $package }
    $after = Get-SfxtFileHash $exe
    Check "exe-patch ($impl)" ($after -eq $m.exePatches[0].to -and (Get-SfxtFileHash "$($games.cp12)\SFTK.exe.ember-backup") -eq $orig) "$($orig.Substring(0,8)) -> $($after.Substring(0,8))"
    $r = if ($impl -eq 'C++') { Tool exe-restore --game $games.cp12 --package $package } else { Py exe-restore --game $games.cp12 --package $package }
    Check "exe-restore ($impl)" ((Get-SfxtFileHash $exe) -eq $orig -and -not (Test-Path "$($games.cp12)\SFTK.exe.ember-backup")) $r.text
}
$r = Tool exe-patch --game $games.steam --package $package
Check 'exe-patch refuses the Steam exe' ($r.code -ne 0 -and (Get-SfxtFileHash "$($games.steam)\SFTK.exe") -eq $sources.steam.exe) $r.text

Write-Host '== nothing written to the games'
foreach ($k in $games.Keys) {
    $now = Snapshot $games[$k]
    if ($k -eq 'cp12') { $now.Remove('\SFTK.exe'); $b = $before[$k].Clone(); $b.Remove('\SFTK.exe') } else { $b = $before[$k] }   # restored above, by hash
    Check "copy of $k unchanged" (Same $b $now) "$($now.Count) files"
}
Check 'the installs themselves unchanged' ((Get-SfxtFileHash "$Steam\SFTK.exe") -eq $sources.steam.exe -and (Get-SfxtFileHash "$Fix\SFTK.exe") -eq $sources.fix11.exe)

$results | ConvertTo-Json | Set-Content "$Work\results.json"
$failed = @($results | Where-Object { -not $_.ok }).Count
Write-Host "$($results.Count - $failed) passed, $failed failed (results: $Work\results.json)"
if (-not $Keep) { Remove-Item -Recurse -Force "$Work\games", "$Work\overlays" }
if ($failed) { exit 1 }
exit 0
