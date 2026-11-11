#Requires -Version 7.2
<#
.SYNOPSIS
testpc-dropin: one game on the test PC in the portable drop-in layout, started by SFTK.exe itself (no launcher), until
the main menu with the sidecar loaded. Run on DEV; the game runs on the test PC (skill sfxt-testpc).

.DESCRIPTION
On the test PC, under -RemoteRoot (default E:\GAMES\sfxt-bin\dropin):
  Street Fighter X Tekken\  a junction copy of -Source (archive, patch, resource, stream, XLiveLessNess\dlc as junctions,
                            the small root files and its xlive.dll copied): the source is never written
  SFxT Ember\               the package zip, unpacked; data\documents seeded from -SaveSeed (SFXT_DOCUMENTS=instance in
                            its sfxt.env), so the boot is past the first start
Then SfxtPatch build (the overlay, from the game's own files), Install-DropIn.ps1 -Force, and SFTK.exe started from a
scheduled task in the console session. Pass: within -TimeoutSeconds
  xlive.log   drop-in: SfxtSidecar.dll <version> loaded from <SFxT Ember>
  sfxt.log    sidecar: SFxT Ember <version>, Community... build
  sfxt.log    menu: the main menu takes input
The game is closed, the task removed and <data> brought back to -OutDir; testpc.lock is held throughout.

.EXAMPLE
scripts\package.ps1
scripts\portable\Invoke-DropInBoot.ps1 -Zip dist\sfxt-ember-1.0.0-beta.1.zip -OutDir D:\sfxt-re\tmp\e2e-runs\20261110-2000-testpc-dropin
scripts\portable\Invoke-DropInBoot.ps1 -Zip dist\sfxt-ember-1.0.0-beta.1.zip -DryRun
#>
param(
    [Parameter(Mandatory)][string]$Zip,
    [string]$OutDir = "D:\sfxt-re\tmp\e2e-runs\$(Get-Date -Format yyyyMMdd-HHmm)-testpc-dropin",
    [string]$Ssh = 'fraccie@192.168.0.189',
    [string]$User = 'fraccie',
    [string]$Source = 'F:\Street Fighter X Tekken Rollback ALPHA\Street Fighter X Tekken',
    [string]$RemoteRoot = 'E:\GAMES\sfxt-bin\dropin',
    [string]$SaveSeed = 'D:\sfxt-re\tmp\e2e-seeds\past-unlock',
    [string]$Lock = 'D:\sfxt-re\tmp\testpc.lock',
    [int]$TimeoutSeconds = 180,
    [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
Import-Module (Join-Path $repo 'scripts\e2e\TestPc.psm1') -Force
function Q([string]$Text) { "'" + $Text.Replace("'", "''") + "'" }

$Zip = (Resolve-Path -LiteralPath $Zip).Path
$game = Join-Path $RemoteRoot 'Street Fighter X Tekken'
$ember = Join-Path $RemoteRoot 'SFxT Ember'
$data = Join-Path $ember 'data'
$task = 'SfxtDropIn'
$links = 'archive', 'patch', 'resource', 'stream', 'XLiveLessNess\dlc'
$files = 'SFTK.exe', 'SFTK.exe.cfg', 'SFTK.exe.cat', 'default_input.ini', 'GameuxInstallHelper.dll', 'GDFSFTK.dll', 'xlive.dll'

# The layout and the install. Any previous drop-in run's folder is replaced (its junctions removed, never followed).
$setup = @"
`$ErrorActionPreference = 'Stop'
`$root = $(Q $RemoteRoot); `$game = $(Q $game); `$ember = $(Q $ember); `$source = $(Q $Source)
if (Get-Process SFTK -ErrorAction SilentlyContinue) { 'problem an SFTK.exe is running'; return }
if (Test-Path -LiteralPath `$game) {
    foreach (`$link in @($(($links | ForEach-Object { Q $_ }) -join ', '))) { `$p = Join-Path `$game `$link; if (Test-Path -LiteralPath `$p) { (Get-Item -LiteralPath `$p -Force).Delete() } }
    Remove-Item -LiteralPath `$game -Recurse -Force
}
if (Test-Path -LiteralPath `$ember) { Remove-Item -LiteralPath `$ember -Recurse -Force }
New-Item -ItemType Directory -Force `$game, `$ember | Out-Null
foreach (`$link in @($(($links | ForEach-Object { Q $_ }) -join ', '))) {
    `$p = Join-Path `$game `$link
    New-Item -ItemType Directory -Force (Split-Path `$p) | Out-Null
    New-Item -ItemType Junction -Path `$p -Target (Join-Path `$source `$link) | Out-Null
}
foreach (`$f in @($(($files | ForEach-Object { Q $_ }) -join ', '))) { Copy-Item -LiteralPath (Join-Path `$source `$f) (Join-Path `$game `$f) }
Expand-Archive -LiteralPath (Join-Path `$root 'ember.zip') -DestinationPath `$ember
Set-Content -LiteralPath (Join-Path `$ember 'sfxt.env') -Value 'SFXT_DOCUMENTS=instance'
New-Item -ItemType Directory -Force (Join-Path `$ember 'data\documents') | Out-Null
& C:\Windows\System32\tar.exe -xf (Join-Path `$root 'seed.tar') -C (Join-Path `$ember 'data\documents')
& (Join-Path `$ember 'SfxtPatch.exe') build --game `$game
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path `$ember 'Install-DropIn.ps1') -Root `$root -Force
if (`$LASTEXITCODE) { "problem Install-DropIn exit `$LASTEXITCODE"; return }
`$action = New-ScheduledTaskAction -Execute (Join-Path `$game 'SFTK.exe') -WorkingDirectory `$game
`$principal = New-ScheduledTaskPrincipal -UserId $(Q $User) -LogonType Interactive
Register-ScheduledTask -TaskName '$task' -Action `$action -Principal `$principal -Force | Out-Null
Start-ScheduledTask -TaskName '$task'
'started'
"@

# One look at the logs: the three lines, each 1 or 0.
$poll = @"
`$data = $(Q $data)
function Has([string]`$file, [string]`$pattern) { `$p = Join-Path `$data `$file; [int]((Test-Path -LiteralPath `$p) -and [bool](Select-String -LiteralPath `$p -Pattern `$pattern -Quiet)) }
"dropin `$(Has 'xlive.log' 'drop-in: SfxtSidecar\.dll \S+ loaded from') sidecar `$(Has 'sfxt.log' 'sidecar: SFxT Ember .*, Community.* build') menu `$(Has 'sfxt.log' 'menu: the main menu takes input') alive `$([int][bool](Get-Process SFTK -ErrorAction SilentlyContinue | Where-Object Path -Like $(Q "$game\*")))"
"@

$end = @"
Get-Process SFTK, sfxt-bridge -ErrorAction SilentlyContinue | Where-Object Path -Like $(Q "$RemoteRoot\*") | Stop-Process -Force
Unregister-ScheduledTask -TaskName '$task' -Confirm:`$false -ErrorAction SilentlyContinue
'ended'
"@

if ($DryRun) {
    "lock     $Lock"
    "copy     $Zip -> $Ssh`:$RemoteRoot\ember.zip; $SaveSeed (tar) -> $RemoteRoot\seed.tar"
    "setup    (remote pwsh):`n$setup"
    "poll     every 5 s up to $TimeoutSeconds s (remote pwsh):`n$poll"
    "end      (remote pwsh):`n$end"
    "logs     $Ssh`:$data (without documents) -> $OutDir\testpc\data"
    return
}

New-Item -ItemType Directory -Force $OutDir | Out-Null
Enter-E2eLock -Path $Lock -Owner "testpc-dropin $PID" -MaxMinutes 30
$verdict = $null
try {
    [void](Invoke-E2eRemote $Ssh "New-Item -ItemType Directory -Force $(Q $RemoteRoot) | Out-Null")
    $out = & wsl -e scp -o BatchMode=yes (ConvertTo-E2eWslPath $Zip) "${Ssh}:$(($RemoteRoot -replace '\\', '/'))/ember.zip" 2>&1
    if ($LASTEXITCODE) { throw "scp of the zip failed: $out" }
    $tar = Join-Path ([IO.Path]::GetTempPath()) "dropin-seed-$PID.tar"
    & C:\Windows\System32\tar.exe -cf $tar -C $SaveSeed .
    $out = & wsl -e scp -o BatchMode=yes (ConvertTo-E2eWslPath $tar) "${Ssh}:$(($RemoteRoot -replace '\\', '/'))/seed.tar" 2>&1
    Remove-Item $tar -Force
    if ($LASTEXITCODE) { throw "scp of the save seed failed: $out" }
    $lines = Invoke-E2eRemote $Ssh $setup
    $lines | Set-Content (Join-Path $OutDir 'setup.txt')
    if (($lines -join "`n") -notmatch '(?m)^started$' -or ($lines -match '^problem')) { throw "setup failed:`n$($lines -join "`n")" }
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    $state = ''
    while ((Get-Date) -lt $deadline) {
        Start-Sleep -Seconds 5
        $state = (Invoke-E2eRemote $Ssh $poll) -join ' '
        Write-Host "$(Get-Date -Format HH:mm:ss) $state"
        if ($state -match 'dropin 1 sidecar 1 menu 1') { $verdict = 'PASS'; break }
        if ($state -match 'alive 0') { $verdict = 'FAIL (the game ended)'; break }
    }
    if (-not $verdict) { $verdict = "FAIL (not at the main menu with the sidecar in $TimeoutSeconds s: $state)" }
} finally {
    try { [void](Invoke-E2eRemote $Ssh $end) } catch { Write-Host "end: $($_.Exception.Message)" }
    try {
        [void](Invoke-E2eRemote $Ssh "Remove-Item -LiteralPath $(Q "$data\documents") -Recurse -Force -ErrorAction SilentlyContinue")
        Copy-E2eFolderFromRemote -Ssh $Ssh -Remote $data -Local (Join-Path $OutDir 'testpc\data')
    } catch { Write-Host "logs: $($_.Exception.Message)" }
    Exit-E2eLock $Lock
}
"testpc-dropin: $verdict (logs in $OutDir)"
if ($verdict -ne 'PASS') { exit 1 }
