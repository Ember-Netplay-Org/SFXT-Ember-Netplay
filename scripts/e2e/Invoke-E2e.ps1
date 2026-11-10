#Requires -Version 7.2
<#
.SYNOPSIS
Runs one e2e scenario/cell with N real game instances on this PC and judges it (TEST_PLAN §5, BUILD_PLAN E2H).

.DESCRIPTION
1. Plans the run from matrix.json and checks the PC (game sha, nothing of ours already running, free ports). It takes
   DEV's desktop lock for a game on this PC and, in two-machine scenarios (two-pc), the other machine's lock, checks
   that machine too and copies its instances' packages there (TestPc.psm1).
2. Builds out\e2e\<stamp>-<scenario>[-<cell>]\ : the package per instance, sfxt.env, plan.json, provenance.json,
   artifacts.json; each instance's Documents folder starts from the save seed (matrix.json saveSeed or -SaveSeed;
   NOTICES.md), so no first start and no unlock notice is needed; -SaveRecipe runs per instance.
3. Starts the hub (hub scenarios), then each instance through the launcher, and runs every instance's flow
   (matrix.json preflight + flows\<role>-<flow>.flow) until the end or the first failure.
4. Stops only the processes it started, collects dumps, writes results.json, and runs Test-E2eVerdict.ps1.

-DryRun stops after step 2 and prints the run folder (no preflight, nothing started).
Exit code: 0 pass, 1 fail, 2 invalid, 77 skipped (no interactive desktop for the game).

.EXAMPLE
scripts\e2e\Invoke-E2e.ps1 -Scenario two-hub
scripts\e2e\Invoke-E2e.ps1 -Scenario two-rollback -Cell 100-10-3 -Package dist\sfxt-ember-1.0.0.zip
scripts\e2e\Invoke-E2e.ps1 -Scenario two-hub -DryRun
scripts\e2e\Invoke-E2e.ps1 -Scenario testpc-4 -Cell hub-seats -OutDir D:\sfxt-re\tmp\e2e-runs\<stamp>-testpc4
    (four games on the test PC alone, each in its own game copy, windowed and tiled, through a hub there)
scripts\e2e\Invoke-E2e.ps1 -Scenario testpc-2 -Cell hub-seats -Group b -OutDir D:\sfxt-re\tmp\e2e-runs\<stamp>-b
    (two games in the test PC's instance group b, beside a two-game run in group a; Invoke-E2eMatrix.ps1 packs runs so)
#>
using module .\Flow.psm1
using module .\E2e.psm1
using module .\TestPc.psm1
param(
    [Parameter(Mandatory)][string]$Scenario,
    [string]$Cell,                          # default: the scenario's first cell
    [string]$Package,                       # a package zip or folder; default the newest dist\sfxt-ember-*.zip
    [string]$GameDir,                       # default matrix.json game.dir (never modified)
    [string]$OutDir,                        # default out\e2e
    [string]$Stamp = (Get-Date -Format 'yyyyMMdd-HHmmss'),
    [hashtable]$ExtraEnv = @{},             # extra sfxt.env values for every instance
    [string]$SaveSeed,                      # each instance's Documents to start from; default matrix.json saveSeed, 'none' = a first start
    [scriptblock]$SaveRecipe,               # param($Instance, $Plan, $Run): runs once per instance before any launch
    [string]$Matrix = (Join-Path $PSScriptRoot 'matrix.json'),
    [string]$Group,                         # an instance group of the games' machine (matrix.json machines.<m>.groups); default the whole machine
    [switch]$DryRun,
    [switch]$KeepRunning                    # leave the games running at the end (debugging a flow)
)
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$m = Read-E2eMatrix -Path $Matrix
if (-not $GameDir) { $GameDir = $m.game.dir }
if (-not $OutDir) { $OutDir = Join-Path $root 'out\e2e' }
New-Item -ItemType Directory -Force $OutDir | Out-Null
$OutDir = (Resolve-Path -LiteralPath $OutDir).Path

$plan = Resolve-E2ePlan -Matrix $m -Scenario $Scenario -Cell $Cell -OutDir $OutDir -Stamp $Stamp -ExtraEnv $ExtraEnv -Group $Group
# Each run its own ssh master: the run beside it (the other group) never loses a call when this one closes its master.
Set-E2eSshChannel -Name $(if ($Group) { "group-$Group" } else { 'pc' })
$run = $plan.run
$pkg = Resolve-E2ePackage -Package $Package -Root $root

$remote = @($plan.instances | Where-Object { $_['remote'] })
if (-not $DryRun) {
    $startMode = Get-E2eStartMode
    if (-not $startMode) { Write-Host 'skipped: no user is logged on, and the game needs an interactive desktop'; exit 77 }
    Test-E2ePreflight -Matrix $m -Plan $plan -GameDir $GameDir
    $flows = Get-E2eFlows -Matrix $m -Plan $plan -FlowDir (Join-Path $PSScriptRoot 'flows')
}
# A dry run lists the folders only: it neither needs nor copies the seed.
$seed = if ($DryRun) { $null } else { Resolve-E2eSaveSeed -Matrix $m -Plan $plan -SaveSeed $SaveSeed }
$plan['saveSeed'] = $seed
if (-not $DryRun) { Write-Host "save seed: $(if ($seed) { $seed } else { 'none (a first start)' })" }
New-E2eRunFolder -Plan $plan -Run $run -Package $pkg -SaveSeed $seed -SaveRecipe $SaveRecipe
Write-E2eArtifacts -Run $run -Plan $plan -Package $pkg
if ($DryRun) {
    Get-E2eRunListing -Run $run | Write-Host
    Write-Host "dry run: $run"
    exit 0
}
Write-E2eProvenance -Run $run -Plan $plan -Root $root -GameDir $GameDir -Package $pkg
Write-Host "e2e $($plan.scenario)/$($plan.cell): $run"

# The owner's rule: a game on DEV only under DEV's desktop lock, one on the test PC only under its lock (held on DEV):
# the whole machine's and every instance group's, or with -Group that group's only (Enter-E2eMachineLocks).
$held = [System.Collections.Generic.List[string]]::new()
$io = $null
$hub = $null
$results = $null
$flowResult = @{ passed = $false; failure = 'the run did not start'; results = @(); vars = @{} }
try {
    if (@($plan.instances | Where-Object { -not $_['remote'] })) { Enter-E2eLock -Path $m.desktopLock -Owner "Invoke-E2e $($plan.scenario) $run"; $held.Add($m.desktopLock) }
    Enter-E2eMachineLocks -Plan $plan -Owner "Invoke-E2e $($plan.scenario) $run" -Held $held
    if ($remote) {
        Test-E2eRemotePreflight -Matrix $m -Plan $plan
        Publish-E2eRemote -Plan $plan -Run $run -SaveSeed $seed
        $io = [E2eTwoPcIo]::new($run, $plan, $GameDir, $startMode)
    } else {
        $io = [E2eLiveIo]::new($run, $plan, $GameDir, $startMode)
    }
    # A hub on another machine (every game of the run there, testpc-<n>) runs there; Complete-E2eRemote stops it.
    if ($plan.hub -and $plan.hub['remote']) { $io.StartHub() }
    elseif ($plan.hub) { $hub = Start-E2eHub -Run $run -Plan $plan }
    $wanted = @($plan.instances | ForEach-Object { Get-E2eEnvVars $_.env }) | Sort-Object -Unique
    $flowResult = Invoke-E2eFlows -Flows $flows -Io $io -WantedVars $wanted
} catch {
    $flowResult.failure = "harness: $($_.Exception.Message)"
    Write-Host "harness error: $($_.Exception.Message)`n$($_.ScriptStackTrace)"
} finally {
    try {
        if ($io) {
            $results = Complete-E2eRun -Io $io -Hub $hub -FlowResult $flowResult -KeepRunning:$KeepRunning
            if ($io -is [E2eTwoPcIo]) { Complete-E2eRemote -Io $io -Results $results -KeepRunning:$KeepRunning }
        } elseif ($remote -and -not $KeepRunning) { Remove-E2eRemoteRun -Plan $plan }
    } finally {
        # Games left running keep their locks: whoever closes them removes the files.
        # The group locks before the machine's, the reverse of how they were taken.
        if ($KeepRunning -and $held.Count) { Write-Host "the games keep running; remove $($held -join ', ') once they are closed" }
        else { for ($n = $held.Count - 1; $n -ge 0; $n--) { Exit-E2eLock $held[$n] } }
    }
}
if (-not $results) { Write-Host "the run did not start: $($flowResult.failure)"; exit 1 }
& (Join-Path $PSScriptRoot 'Test-E2eVerdict.ps1') -Run $run
$verdictCode = $LASTEXITCODE
if (-not $results.flowsPassed) { Write-Host "flows failed: $($results.failure)"; exit 1 }
if (-not $results.artifactsUnchanged) { Write-Host 'the package files changed during the run (see artifacts.json)'; exit 1 }
exit $verdictCode
