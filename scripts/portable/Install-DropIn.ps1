<#
.SYNOPSIS
Installs (or removes) the SFxT Ember drop-in start in a portable folder: SFTK.exe started by itself brings Ember up.

.DESCRIPTION
The portable layout (docs/guides/PORTABLE.md):
  <Root>\Street Fighter X Tekken\SFTK.exe     the game, unchanged
  <Root>\Street Fighter X Tekken\xlive.dll    Ember's (from the Ember folder)
  <Root>\Street Fighter X Tekken\ember.ini    EmberDir=..\SFxT Ember
  <Root>\SFxT Ember\                         the release zip (SfxtSidecar.dll, GGPO.dll, sfxt-bridge.exe, ...)
  <Root>\SFxT Ember\data\                    logs and settings

XLiveLessNess stays: its xlive.dll is renamed to xlive.xlln.dll, and nothing in its XLiveLessNess\ folder is touched
(Ember's xlive.dll reads the DLC packs from XLiveLessNess\dlc). -Uninstall renames xlive.xlln.dll back, so the game runs
on XLiveLessNess again. An xlive.dll that is neither Ember's nor XLiveLessNess's is kept as xlive.pre-ember.dll. An
older "stub" install (a small SFTK.exe that started SFTK.game.exe) is undone first.

Repair: drop-ins up to 1.0.0-beta.13 moved XLiveLessNess\dlc to <Ember folder>\dlc and deleted the rest of
XLiveLessNess\. Install and -Uninstall move <Ember folder>\dlc back to XLiveLessNess\dlc when that is missing. The
other XLiveLessNess files those versions deleted do not come back: reinstall XLiveLessNess from its own package to
play without Ember.

Before changing anything it checks that the game's SFTK.exe is a build Ember supports (patch\manifest.json), that the
Ember folder's xlive.dll and SfxtSidecar.dll are one release, that this xlive.dll no longer needs
sfxt_xlive_compat.dll, and (SfxtPatch verify) that the game data lines up with the Ember SFxT Patch.

Without -Force (or -Confirm) it only prints what it would do. Run it again to update after replacing the Ember
folder's files with a newer release: it replaces the game folder's xlive.dll and keeps ember.ini.

From the Ember folder, -Root defaults to its parent and -EmberFolder to its name. An Ember folder inside the game
folder (<game>\SFxT Ember, ember.ini EmberDir=SFxT Ember) is found too.

.EXAMPLE
.\Install-DropIn.ps1
.\Install-DropIn.ps1 -Force
.\Install-DropIn.ps1 -Root 'F:\Games\Street Fighter X Tekken - Ember Netplay Edition'
.\Install-DropIn.ps1 -Root 'F:\Games\Street Fighter X Tekken - Ember Netplay Edition' -Force
.\Install-DropIn.ps1 -Root 'F:\Games\Street Fighter X Tekken - Ember Netplay Edition' -Uninstall -Force
#>
[CmdletBinding(SupportsShouldProcess = $true, ConfirmImpact = 'High')]
param(
    [string]$Root = '',            # default: run from the Ember folder, its parent
    [switch]$Uninstall,
    [switch]$KeepXlln,             # no effect: XLiveLessNess is always kept now (it was the opt-in before)
    [switch]$Force,
    [string]$GameFolder = 'Street Fighter X Tekken',
    [string]$EmberFolder = 'SFxT Ember',
    [string]$EmberDir = '',        # the Ember folder anywhere else (absolute); ember.ini then names it by its full path
    [string]$PatchTool = ''   # default: <Ember folder>\SfxtPatch.exe (the tests give a stand-in)
)
# Windows PowerShell 5.1 and PowerShell 7 alike: a player runs it from the release zip.
$ErrorActionPreference = 'Stop'

if (-not $Root) {
    # From the release folder itself (the zip ships this script): <Root>\<EmberFolder>\Install-DropIn.ps1.
    if (-not (Test-Path -LiteralPath (Join-Path $PSScriptRoot 'SfxtSidecar.dll'))) { Write-Host 'refused: pass -Root <the folder that holds the game folder and the Ember folder>'; exit 1 }
    $Root = Split-Path $PSScriptRoot -Parent
    if (-not $PSBoundParameters.ContainsKey('EmberFolder')) { $EmberFolder = Split-Path $PSScriptRoot -Leaf }
    # The Ember folder inside the game folder: <game>\<EmberFolder>\Install-DropIn.ps1.
    if (-not $PSBoundParameters.ContainsKey('GameFolder') -and -not $EmberDir -and
        ((Test-Path -LiteralPath (Join-Path $Root 'SFTK.exe')) -or (Test-Path -LiteralPath (Join-Path $Root 'SFTK.game.exe')))) {
        $GameFolder = Split-Path $Root -Leaf
        $Root = Split-Path $Root -Parent
        $EmberDir = $PSScriptRoot
    }
}
$game = Join-Path $Root $GameFolder
$ember = if ($EmberDir) { $EmberDir.TrimEnd('\') } else { Join-Path $Root $EmberFolder }
$plan = New-Object System.Collections.ArrayList   # @{ Text; Do } in order

function Stop-DropIn([string]$Why) {
    Write-Host "refused: $Why"
    Write-Host 'Nothing was changed.'
    exit 1
}

function Add-Step([string]$Text, [scriptblock]$Do) { [void]$plan.Add(@{ Text = $Text; Do = $Do }) }

function Get-Sha256([string]$Path) { (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant() }

# The export table of a PE file: its exported names and its forwarders ("dll.#ordinal" or "dll.name").
function Get-PeExports([string]$Path) {
    $b = [IO.File]::ReadAllBytes($Path)
    $pe = [BitConverter]::ToInt32($b, 0x3C)
    if ($pe -le 0 -or $pe + 24 -ge $b.Length -or [BitConverter]::ToUInt32($b, $pe) -ne 0x4550) { throw "$Path is not a PE file" }
    $sections = [BitConverter]::ToUInt16($b, $pe + 6)
    $optional = $pe + 24
    $optionalSize = [BitConverter]::ToUInt16($b, $pe + 20)
    $directories = $optional + $(if ([BitConverter]::ToUInt16($b, $optional) -eq 0x20b) { 112 } else { 96 })
    $exportRva = [BitConverter]::ToUInt32($b, $directories)
    $exportSize = [BitConverter]::ToUInt32($b, $directories + 4)
    $table = @()
    for ($i = 0; $i -lt $sections; $i++) {
        $s = $optional + $optionalSize + 40 * $i
        $table += , @([BitConverter]::ToUInt32($b, $s + 12), [Math]::Max([BitConverter]::ToUInt32($b, $s + 8), [BitConverter]::ToUInt32($b, $s + 16)), [BitConverter]::ToUInt32($b, $s + 20))
    }
    $offset = {
        param([uint32]$rva)
        foreach ($t in $table) { if ($rva -ge $t[0] -and $rva -lt $t[0] + $t[1]) { return [int]($rva - $t[0] + $t[2]) } }
        throw "$Path`: RVA 0x$('{0:x}' -f $rva) is in no section"
    }
    $text = {
        param([int]$at)
        $end = $at
        while ($end -lt $b.Length -and $b[$end] -ne 0) { $end++ }
        [Text.Encoding]::ASCII.GetString($b, $at, $end - $at)
    }
    $result = [pscustomobject]@{ Names = @(); Forwarders = @() }
    if (-not $exportRva) { return $result }
    $dir = & $offset $exportRva
    $functions = [BitConverter]::ToUInt32($b, $dir + 20)
    $names = [BitConverter]::ToUInt32($b, $dir + 24)
    $addresses = & $offset ([BitConverter]::ToUInt32($b, $dir + 28))
    if ($names) {
        $nameTable = & $offset ([BitConverter]::ToUInt32($b, $dir + 32))
        $result.Names = @(for ($i = 0; $i -lt $names; $i++) { & $text (& $offset ([BitConverter]::ToUInt32($b, $nameTable + 4 * $i))) })
    }
    $result.Forwarders = @(for ($i = 0; $i -lt $functions; $i++) {
            $rva = [BitConverter]::ToUInt32($b, $addresses + 4 * $i)
            if ($rva -ge $exportRva -and $rva -lt $exportRva + $exportSize) { & $text (& $offset $rva) }
        })
    $result
}

# Whose xlive.dll a file is: ember, xlln or other.
function Get-XliveKind([string]$Path) {
    $info = (Get-Item -LiteralPath $Path).VersionInfo
    if ("$($info.ProductName)" -eq 'SFxT Ember') { return 'ember' }
    if ("$($info.ProductName) $($info.FileDescription)" -match 'LiveLessNess') { return 'xlln' }
    try { if ((Get-PeExports $Path).Names -contains 'EmberNet_Version') { return 'ember' } } catch { }   # an Ember from before DROPIN
    'other'
}

# The Ember SFxT Patch's executables (patch\manifest.json): sha256 -> @{ name; supported }.
function Get-KnownExes {
    $manifest = Join-Path $ember 'patch\manifest.json'
    if (-not (Test-Path -LiteralPath $manifest)) { Stop-DropIn "$manifest is missing: is '$ember' the SFxT Ember release folder?" }
    $known = @{}
    foreach ($e in (Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json).executables) { $known[$e.sha256.ToLowerInvariant()] = $e }
    $known
}

function Format-Size([long]$Bytes) { if ($Bytes -ge 1MB) { '{0:N1} MB' -f ($Bytes / 1MB) } else { '{0:N0} KB' -f ($Bytes / 1KB) } }

# Repair: an older drop-in moved XLiveLessNess\dlc to <Ember folder>\dlc. Plans the move back when only the Ember copy
# exists; says so and leaves both when both do.
function Add-DlcRepair {
    $xllnDlc = Join-Path $game 'XLiveLessNess\dlc'
    $emberDlc = Join-Path $ember 'dlc'
    if (-not (Test-Path -LiteralPath $emberDlc -PathType Container)) { return }
    if (Test-Path -LiteralPath $xllnDlc) {
        Write-Host "Both $xllnDlc and $emberDlc exist: both are kept. Ember reads XLiveLessNess\dlc; the copy in the Ember folder can be deleted."
        return
    }
    Add-Step "repair: move the DLC packs back from $emberDlc to XLiveLessNess\dlc (an older drop-in moved them)" {
        New-Item -ItemType Directory -Force (Split-Path $xllnDlc -Parent) | Out-Null
        if ([IO.Path]::GetPathRoot($emberDlc) -eq [IO.Path]::GetPathRoot($xllnDlc)) {
            Move-Item -LiteralPath $emberDlc $xllnDlc
        } else {
            # Move-Item cannot move a folder to another drive.
            Copy-Item -LiteralPath $emberDlc $xllnDlc -Recurse
            Remove-Item -LiteralPath $emberDlc -Recurse -Force
        }
    }.GetNewClosure()
}

# Prints the plan, then runs it with -Force, or with -Confirm once the user says yes. Returns 'none' (nothing to do),
# 'dry' (printed only) or 'done'.
function Invoke-Plan([string]$What) {
    if ($plan.Count -eq 0) {
        Write-Host "Nothing to do: the drop-in's $What is already done."
        return 'none'
    }
    Write-Host "SFxT Ember drop-in, $What in $game"
    Write-Host 'It will:'
    foreach ($step in $plan) { Write-Host "  - $($step.Text)" }
    if (-not $Force -and -not $script:ConfirmGiven) {
        Write-Host 'Nothing was changed (a dry run). Run it again with -Force to do it, or with -Confirm to be asked first.'
        return 'dry'
    }
    if (-not $Force -and -not $script:Cmdlet.ShouldProcess($game, $What)) { Write-Host 'Nothing was changed.'; return 'dry' }
    foreach ($step in $plan) {
        & $step.Do | Out-Null
        Write-Host "  done: $($step.Text)"
    }
    'done'
}
$script:ConfirmGiven = $PSBoundParameters.ContainsKey('Confirm')
$script:Cmdlet = $PSCmdlet

if (-not (Test-Path -LiteralPath (Join-Path $game 'SFTK.exe')) -and -not (Test-Path -LiteralPath (Join-Path $game 'SFTK.game.exe'))) {
    Stop-DropIn "no SFTK.exe in '$game' (-Root is the folder that holds '$GameFolder' and '$EmberFolder')"
}
$gameXlive = Join-Path $game 'xlive.dll'
$ini = Join-Path $game 'ember.ini'

if ($Uninstall) {
    # Ember's files only: ember.ini and its xlive.dll, then a kept xlive.dll back in its place.
    if (Test-Path -LiteralPath $ini) { Add-Step 'remove ember.ini' { Remove-Item -LiteralPath $ini -Force } }
    $emberXlive = (Test-Path -LiteralPath $gameXlive) -and (Get-XliveKind $gameXlive) -eq 'ember'
    if ($emberXlive) { Add-Step "remove Ember's xlive.dll" { Remove-Item -LiteralPath $gameXlive -Force } }
    $kept = $null
    if (-not (Test-Path -LiteralPath $gameXlive) -or $emberXlive) {
        foreach ($name in 'xlive.xlln.dll', 'xlive.pre-ember.dll') {
            if (Test-Path -LiteralPath (Join-Path $game $name)) { $kept = $name; break }
        }
    }
    if ($kept) {
        $from = Join-Path $game $kept
        Add-Step "rename $kept back to xlive.dll" { Rename-Item -LiteralPath $from 'xlive.dll' }.GetNewClosure()
    }
    Add-DlcRepair
    $result = Invoke-Plan 'uninstall'
    if ($result -ne 'dry' -and -not (Test-Path -LiteralPath $gameXlive)) {
        Write-Host 'The game folder has no xlive.dll now, and the game needs one to start. An older drop-in (up to 1.0.0-beta.13)'
        Write-Host 'removed XLiveLessNess: reinstall it from its own package to play without Ember, or install the drop-in again.'
    }
    exit 0
}

# --- install: every check first ---------------------------------------------------------------------------------
if (-not (Test-Path -LiteralPath $ember -PathType Container)) { Stop-DropIn "the Ember folder '$ember' is missing (unpack the SFxT Ember release zip there)" }
$known = Get-KnownExes
$exe = Join-Path $game 'SFTK.exe'
$stub = Join-Path $game 'SFTK.game.exe'

# An older stub install: a small SFTK.exe that started the real one, renamed SFTK.game.exe.
$undoStub = $false
if (Test-Path -LiteralPath $stub) {
    $stubSha = Get-Sha256 $stub
    if (-not $known.ContainsKey($stubSha)) { Stop-DropIn "SFTK.game.exe (sha $($stubSha.Substring(0, 8))) is not a game exe the Ember SFxT Patch knows, so the old stub install is not undone" }
    if ((Test-Path -LiteralPath $exe) -and ((Get-Item -LiteralPath $exe).Length -ge 1MB -or $known.ContainsKey((Get-Sha256 $exe)))) {
        Stop-DropIn 'the game folder has both SFTK.exe and SFTK.game.exe as game exes; keep one of them'
    }
    $undoStub = $true
    $exeSha = $stubSha
} else {
    $exeSha = Get-Sha256 $exe
}
$exeInfo = $known[$exeSha]
if (-not $exeInfo) { Stop-DropIn "SFTK.exe (sha $($exeSha.Substring(0, 8))) is not a build the Ember SFxT Patch knows" }
if (-not $exeInfo.supported) { Stop-DropIn "SFTK.exe is $($exeInfo.name), which Ember does not support" }

$sourceXlive = Join-Path $ember 'xlive.dll'
$sidecar = Join-Path $ember 'SfxtSidecar.dll'
foreach ($f in $sourceXlive, $sidecar) { if (-not (Test-Path -LiteralPath $f)) { Stop-DropIn "$f is missing (unpack the whole SFxT Ember release zip)" } }
$xliveVersion = "$((Get-Item -LiteralPath $sourceXlive).VersionInfo.ProductVersion)"
$sidecarVersion = "$((Get-Item -LiteralPath $sidecar).VersionInfo.ProductVersion)"
if ((Get-XliveKind $sourceXlive) -ne 'ember' -or -not $xliveVersion) { Stop-DropIn "$sourceXlive is not Ember's xlive.dll of a release with the drop-in start" }
if ($xliveVersion -ne $sidecarVersion) {
    Stop-DropIn "xlive.dll is $xliveVersion but SfxtSidecar.dll is $(if ($sidecarVersion) { $sidecarVersion } else { 'of no version' }): copy one release's files together"
}
$compat = @((Get-PeExports $sourceXlive).Forwarders | Where-Object { $_ -like 'sfxt_xlive_compat.*' })
if ($compat.Count) {
    Stop-DropIn ("this Ember xlive.dll ($xliveVersion) still forwards $($compat.Count) offline ordinals to sfxt_xlive_compat.dll " +
        '(BUILD_PLAN D23), which a portable install does not have: the game would not start. It needs an Ember release whose ' +
        'xlive.dll answers them itself (package COMPAT).')
}

if (-not $PatchTool) { $PatchTool = Join-Path $ember 'SfxtPatch.exe' }
if (-not (Test-Path -LiteralPath $PatchTool)) { Stop-DropIn "$PatchTool is missing (unpack the whole SFxT Ember release zip)" }
$buildHint = "Line it up first: `"$PatchTool`" build --game `"$game`" (add --reference <a Complete Edition v1.1 folder> for files the game " +
    "lacks), or start the game once with sfxt-ember-launcher.exe --game `"$game`", which builds the overlay; then run this again."
# The drop-in start has no launcher to line the data up at each start, so it must be lined up already: the overlay
# (<Ember folder>\patch\overlay) is what the sidecar serves and what SfxtPatch verify checks. With a stub install the
# game exe is SFTK.game.exe until it is undone, so verify runs right after that step.
$verify = {
    $out = & $PatchTool verify --game $game 2>&1
    $code = $LASTEXITCODE
    foreach ($line in $out) { Write-Host "    $line" }
    if ($code -ne 0) {
        $note = if ($undoStub) { ' The old stub install was undone (SFTK.exe is the game again); the drop-in was not installed.' } else { '' }
        Write-Host "refused: the game data does not line up with the Ember SFxT Patch (SfxtPatch verify exit $code).$note"
        Write-Host $buildHint
        exit 1
    }
}
if (-not $undoStub) {
    Write-Host "SfxtPatch verify --game `"$game`""
    & $verify
}

# --- what to change ---------------------------------------------------------------------------------------------
if ($undoStub) {
    $cfg = Join-Path $game 'SFTK.exe.cfg'
    $stubCfg = Join-Path $game 'SFTK.game.exe.cfg'
    if (Test-Path -LiteralPath $exe) {
        Add-Step "undo the old stub install: delete the starter SFTK.exe ($(Format-Size (Get-Item -LiteralPath $exe).Length))" { Remove-Item -LiteralPath $exe -Force }
    }
    if (Test-Path -LiteralPath $stubCfg) {
        if (Test-Path -LiteralPath $cfg) { Add-Step 'delete SFTK.game.exe.cfg (a copy of SFTK.exe.cfg)' { Remove-Item -LiteralPath $stubCfg -Force } }
        else { Add-Step 'rename SFTK.game.exe.cfg to SFTK.exe.cfg' { Rename-Item -LiteralPath $stubCfg 'SFTK.exe.cfg' } }
    }
    Add-Step "rename SFTK.game.exe ($($exeInfo.name)) back to SFTK.exe" { Rename-Item -LiteralPath $stub 'SFTK.exe' }
    Add-Step 'check the game data with SfxtPatch verify' $verify
}

# XLiveLessNess's xlive.dll is kept as xlive.xlln.dll (-Uninstall puts it back); its other files and its
# XLiveLessNess\ folder are not touched.
$kind = if (Test-Path -LiteralPath $gameXlive) { Get-XliveKind $gameXlive } else { 'none' }
if ($kind -eq 'xlln') {
    if (Test-Path -LiteralPath (Join-Path $game 'xlive.xlln.dll')) { Stop-DropIn 'xlive.xlln.dll exists already; remove or rename it first' }
    Add-Step "keep XLiveLessNess's xlive.dll as xlive.xlln.dll" { Rename-Item -LiteralPath $gameXlive 'xlive.xlln.dll' }
} elseif ($kind -eq 'other') {
    if (Test-Path -LiteralPath (Join-Path $game 'xlive.pre-ember.dll')) { Stop-DropIn 'xlive.pre-ember.dll exists already; remove or rename it first' }
    $what = (Get-Item -LiteralPath $gameXlive).VersionInfo.FileDescription
    Add-Step "keep the game folder's xlive.dll ($(if ($what) { $what } else { 'not Ember''s, not XLiveLessNess''s' })) as xlive.pre-ember.dll" {
        Rename-Item -LiteralPath $gameXlive 'xlive.pre-ember.dll'
    }
}
Add-DlcRepair

if ($kind -ne 'ember' -or (Get-Sha256 $gameXlive) -ne (Get-Sha256 $sourceXlive)) {
    $verb = if ($kind -eq 'ember') { 'update' } else { 'copy' }
    Add-Step "$verb Ember's xlive.dll $xliveVersion into the game folder" { Copy-Item -LiteralPath $sourceXlive $gameXlive -Force }
}
if (Test-Path -LiteralPath $ini) {
    Write-Host "ember.ini is kept as it is: $((Get-Content -LiteralPath $ini | Where-Object { $_ -match '^\s*EmberDir\s*=' }) -join ' ')"
} else {
    $emberParent = (Split-Path $ember -Parent).TrimEnd('\')
    $relative = if ($emberParent -eq (Split-Path $game -Parent).TrimEnd('\')) { "..\$(Split-Path $ember -Leaf)" }
        elseif ($emberParent -eq $game.TrimEnd('\')) { Split-Path $ember -Leaf }
        else { (Resolve-Path -LiteralPath $ember).Path }
    $text = "# SFxT Ember drop-in start (docs/guides/PORTABLE.md), read by Ember's xlive.dll beside it.`r`n" +
        "# EmberDir: the Ember folder, relative to this folder. Portable=1: logs and settings in <EmberDir>\data.`r`n" +
        "# Enabled=0: the game on Ember's xlive.dll without the rest of Ember.`r`n" +
        "EmberDir=$relative`r`nPortable=1`r`nEnabled=1`r`n"
    Add-Step "write ember.ini (EmberDir=$relative)" { [IO.File]::WriteAllText($ini, $text) }.GetNewClosure()
}

[void](Invoke-Plan 'install')
exit 0
