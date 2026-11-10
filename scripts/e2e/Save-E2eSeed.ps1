#Requires -Version 7.2
<#
.SYNOPSIS
Keeps an instance's Documents folder from a finished e2e run as the save seed every later run starts from
(matrix.json saveSeed; docs/design/online/NOTICES.md "The e2e save seed").

.DESCRIPTION
Make the run with no seed, so the instance goes through the game's first start on its own Documents
(SFXT_DOCUMENTS=instance): the save question, the DLC checks, the tutorial question and the unlock notices, all
answered by FLOW (SFXT_ROOM host). For example, on the test PC:
    scripts\e2e\Invoke-E2e.ps1 -Scenario lobby-pc -SaveSeed none
Then keep its Documents:
    scripts\e2e\Save-E2eSeed.ps1 -Run out\e2e\<stamp>-lobby-pc
The instance must have reached a main menu that takes input (`menu: the main menu takes input`) after its notices,
and the game must have saved since (save.dat newer than the first start's LIST): what the notices marked as seen is in
the save only from then on. A run with the seed then shows none of them (NOTICES.md §6). The seed is never a player's save (BUILD_PLAN FIRST-START): only a run's own folder is
taken. A seed.json beside it records where it came from.
#>
param(
    [Parameter(Mandatory)][string]$Run,  # the run folder (out\e2e\<stamp>-<scenario>)
    [int]$Instance = 0,
    [string]$Seed,                       # default: matrix.json saveSeed.dir
    [switch]$Force                       # replace an existing seed
)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'E2e.psm1')
if (-not $Seed) { $Seed = [string](Read-E2eMatrix).saveSeed.dir }
$data = Join-Path $Run "i$Instance\data"
$documents = Join-Path $data 'documents'
$log = Join-Path $data 'sfxt.log'
$saves = @(Get-ChildItem -LiteralPath (Join-Path $documents 'CAPCOM\SFTK\savedata') -Directory -ErrorAction SilentlyContinue |
    Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'save.dat') })
if (-not $saves) { throw "no save in $documents (CAPCOM\SFTK\savedata\<xuid>\save.dat): was the run made with SFXT_DOCUMENTS=instance?" }
if (-not (Test-Path -LiteralPath $log)) { throw "no $log" }
$lines = @(Get-Content -LiteralPath $log)
$ready = @($lines | Select-String -SimpleMatch 'menu: the main menu takes input')
if (-not $ready) { throw "$log never reached a main menu that takes input: its notices were not all answered" }
# The first start writes LIST, the slot files and save.dat together; a later save rewrites save.dat alone (SAVES.md §1),
# silently (the first start's own save shows ID_DLG_SRG_0105, a later one only the auto-save icon).
foreach ($s in $saves) {
    $list = Get-Item -LiteralPath (Join-Path $s.FullName 'LIST') -ErrorAction SilentlyContinue
    $dat = Get-Item -LiteralPath (Join-Path $s.FullName 'save.dat')
    if ($list -and $dat.LastWriteTimeUtc -lt $list.LastWriteTimeUtc.AddSeconds(2)) {
        throw "$($dat.FullName) was not saved again after the first start: the seed would show its notices again"
    }
}
$dialogs = @($lines | Select-String -Pattern '^dialog: (\S+)' | ForEach-Object { $_.Matches[0].Groups[1].Value })
if (Test-Path -LiteralPath $Seed) {
    if (-not $Force) { throw "$Seed already exists: -Force replaces it" }
    Remove-Item -LiteralPath $Seed -Recurse -Force
}
New-Item -ItemType Directory -Force $Seed | Out-Null
Copy-Item (Join-Path $documents '*') $Seed -Recurse -Force
[ordered]@{
    from = (Resolve-Path -LiteralPath $Run).Path
    instance = $Instance
    made = (Get-Date).ToString('o')
    saves = @($saves | ForEach-Object Name)
    saveSha256 = @($saves | ForEach-Object { (Get-FileHash -LiteralPath (Join-Path $_.FullName 'save.dat')).Hash.ToLowerInvariant() })
    dialogs = $dialogs
    ready = @($ready | ForEach-Object Line)
} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $Seed 'seed.json') -Encoding utf8
Write-Host "save seed: $Seed (from $Run i$Instance; dialogs on the way: $($dialogs -join ', '))"
