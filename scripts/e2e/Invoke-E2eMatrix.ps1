#Requires -Version 7.2
<#
.SYNOPSIS
Runs a list of e2e runs on the test PC back to back, two two-game runs at once (one per instance group), and prints a
summary table at the end.

.DESCRIPTION
Each entry is 'scenario[/cell]' (the cell defaults to the scenario's first). A run whose games all fit one instance
group of their machine (matrix.json machines.<m>.groups: up to two games on the test PC) runs with -Group, beside
another such run in the other group; any other run (3-4 games, a game on DEV) has the machine to itself
(MatrixRun.psm1 Select-E2eMatrixNext). The next run starts the moment a group or the machine comes free: no idle gap.
Every run is its own Invoke-E2e.ps1 process, which takes its locks itself (a group's, or the whole machine's and every
group's), with its console in <OutDir>\<stamp>-<scenario>-<cell>-a<attempt>.console.txt. A run that fails (exit other
than 0 and 77) runs again, up to -Attempts times, before the jobs after it. matrix-progress.txt gets a line per start
and end; the table goes to the console and to matrix-summary.txt, the rows to matrix-summary.json.
-DryRun prints the classes and the schedule the estimates make (MatrixRun.psm1), and starts nothing.
Exit code: 0 when every run passed (on some attempt), 1 otherwise.

.EXAMPLE
scripts\e2e\Invoke-E2eMatrix.ps1 -Runs testpc-2/clean, testpc-2/hub-seats, testpc-3/clean, testpc-4/hub-seats -OutDir D:\sfxt-re\tmp\e2e-runs\<stamp>-alpha
scripts\e2e\Invoke-E2eMatrix.ps1 -Runs (Get-Content runs.txt) -DryRun
#>
using module .\E2e.psm1
using module .\MatrixRun.psm1
param(
    [Parameter(Mandatory)][string[]]$Runs,  # 'scenario[/cell]', in the order wanted
    [string]$Package,                       # default the newest dist\sfxt-ember-*.zip, the same for every run
    [string]$OutDir,                        # default out\e2e\<stamp>-matrix
    [int]$Attempts = 2,                     # a failed run runs again up to this many times in all
    [hashtable]$ExtraEnv = @{},             # passed to every run
    [string]$SaveSeed,                      # passed to every run
    [string]$Matrix = (Join-Path $PSScriptRoot 'matrix.json'),
    [int]$PollSeconds = 5,
    [double]$OverheadMinutes = 1.5,         # the estimate (MatrixRun.psm1): per run, then per match
    [double]$MatchMinutes = 3.0,
    [switch]$DryRun,
    [string]$Invoke = (Join-Path $PSScriptRoot 'Invoke-E2e.ps1')   # the run script (tests/e2e/harness_test.ps1 passes a stand-in)
)
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$m = Read-E2eMatrix -Path $Matrix
$jobs = @(New-E2eMatrixJobs -Matrix $m -Runs @($Runs | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ }) -OverheadMinutes $OverheadMinutes -MatchMinutes $MatchMinutes)
$estimate = Get-E2eMatrixSchedule -Jobs $jobs
$estimated = ($estimate | ForEach-Object { $_.End } | Measure-Object -Maximum).Maximum
$alone = ($jobs | ForEach-Object { $_.EstimateMinutes } | Measure-Object -Sum).Sum
foreach ($e in $estimate) {
    Write-Host ([string]::Format([cultureinfo]::InvariantCulture, 'plan {0,6:0.0} - {1,6:0.0} min  {2,-5} {3} ({4} games, {5} matches)', $e.Start, $e.End,
            $(if ($e.Group) { $e.Group } else { 'pc' }), $e.Job.Label(), $e.Job.Games, $e.Job.Battles))
}
Write-Host ([string]::Format([cultureinfo]::InvariantCulture, 'estimate: {0:0.0} min packed, {1:0.0} min one after the other', $estimated, $alone))
if ($DryRun) { exit 0 }

$pkg = Resolve-E2ePackage -Package $Package -Root $root
if (-not $OutDir) { $OutDir = Join-Path $root "out\e2e\$(Get-Date -Format 'yyyyMMdd-HHmmss')-matrix" }
New-Item -ItemType Directory -Force $OutDir | Out-Null
$OutDir = (Resolve-Path -LiteralPath $OutDir).Path
$progress = Join-Path $OutDir 'matrix-progress.txt'
function Write-MatrixLine([string]$Line) { Add-Content -LiteralPath $progress -Value "$(Get-Date -Format s) $Line"; Write-Host $Line }

# A literal for the child's command line: single-quoted, quotes doubled.
function Q([string]$Text) { "'" + $Text.Replace("'", "''") + "'" }
$usedStamps = @{}

function Start-E2eMatrixRun([E2eMatrixJob]$Job, [string]$Group) {
    # A stamp no run of this matrix has had: two runs that start in the same second get the next second.
    $t = Get-Date
    while ($usedStamps.ContainsKey($t.ToString('yyyyMMdd-HHmmss'))) { $t = $t.AddSeconds(1) }
    $stamp = $t.ToString('yyyyMMdd-HHmmss')
    $usedStamps[$stamp] = $true
    $plan = Resolve-E2ePlan -Matrix $m -Scenario $Job.Scenario -Cell $Job.Cell -OutDir $OutDir -Stamp $stamp -Group $Group
    $console = Join-Path $OutDir "$stamp-$($Job.Scenario)-$($Job.Cell)-a$($Job.Attempt).console.txt"
    $words = @('-Scenario', (Q $Job.Scenario), '-Cell', (Q $Job.Cell), '-Package', (Q $pkg), '-OutDir', (Q $OutDir), '-Stamp', (Q $stamp), '-Matrix', (Q $Matrix))
    if ($Group) { $words += '-Group', (Q $Group) }
    if ($SaveSeed) { $words += '-SaveSeed', (Q $SaveSeed) }
    if ($ExtraEnv.Count) { $words += '-ExtraEnv', ('@{ ' + (($ExtraEnv.Keys | Sort-Object | ForEach-Object { "$(Q $_) = $(Q ([string]$ExtraEnv[$_]))" }) -join '; ') + ' }') }
    $command = "& $(Q $Invoke) $($words -join ' ') *> $(Q $console); exit `$LASTEXITCODE"
    $psi = [System.Diagnostics.ProcessStartInfo]::new('pwsh')
    foreach ($a in '-NoProfile', '-NonInteractive', '-Command', $command) { $psi.ArgumentList.Add($a) }
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.WorkingDirectory = $root
    $p = [System.Diagnostics.Process]::Start($psi)
    Write-MatrixLine "start $($Job.Label()) attempt $($Job.Attempt) in $(if ($Group) { "group $Group" } else { 'the whole machine' }): $($plan.run) (pid $($p.Id))"
    @{ Job = $Job; Group = $Group; Process = $p; Run = $plan.run; Console = $console; Started = [DateTime]::UtcNow }
}

$queue = [System.Collections.Generic.List[object]]::new(); $queue.AddRange($jobs)
$running = [System.Collections.Generic.List[object]]::new()
$rows = [System.Collections.Generic.List[object]]::new()
$clock = [System.Diagnostics.Stopwatch]::StartNew()
Write-MatrixLine "matrix of $($jobs.Count) runs in $OutDir, package $pkg"
try {
    while ($queue.Count -or $running.Count) {
        foreach ($r in @($running | Where-Object { $_.Process.HasExited })) {
            [void]$running.Remove($r)
            $code = $r.Process.ExitCode
            $minutes = ([DateTime]::UtcNow - $r.Started).TotalMinutes
            $verdictFile = Join-Path $r.Run 'verdict.json'
            $verdict = try { (Get-Content -LiteralPath $verdictFile -Raw | ConvertFrom-Json).status } catch { '-' }
            $rows.Add(@{ Job = $r.Job; Group = $r.Group; Attempt = $r.Job.Attempt; Exit = $code; Verdict = $verdict; Minutes = $minutes; Run = (Split-Path $r.Run -Leaf) })
            Write-MatrixLine ([string]::Format([cultureinfo]::InvariantCulture, 'end {0} attempt {1}: exit {2}, verdict {3}, {4:0.0} min', $r.Job.Label(), $r.Job.Attempt, $code, $verdict, $minutes))
            # Again before the jobs after it; 77 (no desktop for the game) would only be skipped again.
            if ($code -ne 0 -and $code -ne 77 -and $r.Job.Attempt -lt $Attempts) {
                $again = [E2eMatrixJob]@{ Number = $r.Job.Number; Scenario = $r.Job.Scenario; Cell = $r.Job.Cell; Kind = $r.Job.Kind; Groups = $r.Job.Groups
                    Games = $r.Job.Games; Battles = $r.Job.Battles; EstimateMinutes = $r.Job.EstimateMinutes; Attempt = $r.Job.Attempt + 1 }
                $queue.Insert(0, $again)
            }
        }
        $started = $false
        while ($next = Select-E2eMatrixNext -Queue $queue.ToArray() -Running $running.ToArray()) {
            [void]$queue.Remove($next.Job)
            $running.Add((Start-E2eMatrixRun -Job $next.Job -Group $next.Group))
            $started = $true
        }
        if (-not $started -and $running.Count) { Start-Sleep -Seconds $PollSeconds }
    }
} finally {
    # Stopping the matrix never kills a run: a run stopped half way would leave its games and locks on the test PC.
    foreach ($r in $running) { Write-Host "still running: $($r.Job.Label()) (pid $($r.Process.Id), $($r.Run)); it ends and releases its locks by itself" }
}
$wall = $clock.Elapsed.TotalMinutes
$table = @(Format-E2eMatrixTable -Rows $rows.ToArray() -WallMinutes $wall)
$table | Set-Content -LiteralPath (Join-Path $OutDir 'matrix-summary.txt') -Encoding utf8
@($rows | ForEach-Object { [ordered]@{ number = $_.Job.Number; scenario = $_.Job.Scenario; cell = $_.Job.Cell; group = $_.Group; attempt = $_.Attempt
            exit = $_.Exit; verdict = $_.Verdict; minutes = [math]::Round($_.Minutes, 2); run = $_.Run } }) |
    ConvertTo-Json -Depth 3 | Set-Content -LiteralPath (Join-Path $OutDir 'matrix-summary.json') -Encoding utf8
Write-MatrixLine 'MATRIX DONE'
$table | Write-Host
# Every run passed on its last attempt.
$failed = @($jobs | Where-Object { $n = $_.Number; $last = @($rows | Where-Object { $_.Job.Number -eq $n } | Sort-Object { $_.Attempt })[-1]; -not $last -or $last.Exit -ne 0 })
exit $(if ($failed) { 1 } else { 0 })
