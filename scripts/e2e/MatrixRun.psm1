using module .\E2e.psm1
# Packing a list of e2e runs onto the test PC (Invoke-E2eMatrix.ps1), without any process: which runs can share the
# machine (two runs of up to two games each, one per instance group, matrix.json machines.<m>.groups), which need it
# whole (3-4 games, a game on DEV), the next run to start, a time estimate and the summary table. tests/e2e/harness_test.ps1
# drives the schedule on a manual clock.
Set-StrictMode -Version 3.0

# A run's estimate (minutes): the set-up, boot and end, then each match (its lobby, select screens and battle). From the
# alpha runs of 2026-11-10: a match took 3.7-4.9 min (the lobby to the battle about 2 min of it, the game's own select
# screens), the copy and the end 2-3 min game by game (testpc-3: 64 s and 110 s), about 1.5 min with the one-tar copy
# and the one-call end (not measured yet). E2E-QUICK (2026-11-11, not measured yet): one round of at most 30 s per match
# (SFXT_TEST_ROUNDS=1, SFXT_TEST_TIMER=30) leaves the lobby's 2 min and about 1 min of battle, intros and results: 3.0.
# A guide for planning, never a limit.
$script:OverheadMinutes = 1.5
$script:MatchMinutes = 3.0

class E2eMatrixJob {
    [int]$Number                 # 1.. in the order given
    [string]$Scenario
    [string]$Cell
    [string]$Kind                # 'group': can share the machine; 'whole': needs it alone
    [string[]]$Groups = @()      # the instance groups a 'group' run can take, in order
    [int]$Games
    [int]$Battles
    [double]$EstimateMinutes
    [int]$Attempt = 1
    [string] Label() { return "$($this.Scenario)/$($this.Cell)" }
}

function Get-E2eRunClass {
    <#
    Whether a planned run (Resolve-E2ePlan, no -Group) can take one instance group of its machine: every game on one
    machine other than DEV, which has groups, and no more games than its smallest group's slots. @{ kind; groups; games }.
    #>
    param([Parameter(Mandatory)][hashtable]$Matrix, [Parameter(Mandatory)][System.Collections.IDictionary]$Plan)
    $games = @($Plan.instances).Count
    $machines = @($Plan.instances | ForEach-Object { $_.machine } | Sort-Object -Unique)
    $whole = @{ kind = 'whole'; groups = @(); games = $games }
    if ($machines.Count -ne 1 -or $machines[0] -eq 'dev' -or @($Plan.instances | Where-Object { -not $_['remote'] }).Count) { return $whole }
    $groups = Get-E2eMachineGroups $Matrix.machines[$machines[0]]
    if (-not $groups.Count) { return $whole }
    $smallest = (@($groups.Values | ForEach-Object { @($_.slots).Count }) | Measure-Object -Minimum).Minimum
    if ($games -gt $smallest) { return $whole }
    @{ kind = 'group'; groups = @($groups.Keys); games = $games }
}

function New-E2eMatrixJobs {
    <#
    The jobs for 'scenario[/cell]' entries (the cell defaults to the scenario's first), classified and estimated. Throws
    on an unknown scenario or cell before anything runs.
    #>
    param([Parameter(Mandatory)][hashtable]$Matrix, [Parameter(Mandatory)][string[]]$Runs,
        [double]$OverheadMinutes = $script:OverheadMinutes, [double]$MatchMinutes = $script:MatchMinutes)
    $n = 0
    foreach ($entry in $Runs) {
        $scenario, $cell = $entry.Trim() -split '/', 2
        $plan = Resolve-E2ePlan -Matrix $Matrix -Scenario $scenario -Cell $cell -OutDir 'X:\e2e-matrix' -Stamp 'plan'
        $class = Get-E2eRunClass -Matrix $Matrix -Plan $plan
        $n++
        [E2eMatrixJob]@{
            Number = $n; Scenario = $plan.scenario; Cell = $plan.cell; Kind = $class.kind; Groups = $class.groups
            Games = $class.games; Battles = $plan.battles; EstimateMinutes = $OverheadMinutes + $MatchMinutes * $plan.battles
        }
    }
}

function Select-E2eMatrixNext {
    <#
    The next job to start and where: @{ Job; Group } ('' = the whole machine), or $null to wait. -Queue is the jobs
    not started, in order; -Running the started ones as @{ Job; Group }. Nothing starts beside a whole-machine run.
    With nothing running the queue's first job starts. While group runs go on, the first queued job that fits a free
    group starts in it (a whole-machine job further up waits for the machine to empty), so the groups never stand idle
    while a group job is left.
    #>
    param([AllowEmptyCollection()][object[]]$Queue = @(), [AllowEmptyCollection()][object[]]$Running = @())
    if (-not $Queue.Count) { return $null }
    if (@($Running | Where-Object { -not $_.Group }).Count) { return $null }
    $used = @($Running | ForEach-Object { $_.Group })
    if (-not $Running.Count) {
        $job = $Queue[0]
        return @{ Job = $job; Group = $(if ($job.Kind -eq 'group') { $job.Groups[0] } else { '' }) }
    }
    foreach ($job in $Queue) {
        if ($job.Kind -ne 'group') { continue }
        $free = @($job.Groups | Where-Object { $_ -notin $used })
        if ($free) { return @{ Job = $job; Group = $free[0] } }
    }
    return $null
}

function Get-E2eMatrixSchedule {
    <#
    The schedule Select-E2eMatrixNext makes when every job takes its estimate: @{ Job; Group; Start; End } per job, in
    minutes from the matrix's start, in start order. Every job passes (no retries).
    #>
    param([Parameter(Mandatory)][object[]]$Jobs)
    $queue = [System.Collections.Generic.List[object]]::new(); $queue.AddRange($Jobs)
    $running = [System.Collections.Generic.List[object]]::new()
    $now = 0.0
    $out = [System.Collections.Generic.List[object]]::new()
    while ($queue.Count -or $running.Count) {
        while ($next = Select-E2eMatrixNext -Queue $queue.ToArray() -Running $running.ToArray()) {
            $entry = @{ Job = $next.Job; Group = $next.Group; Start = $now; End = $now + $next.Job.EstimateMinutes }
            [void]$queue.Remove($next.Job); $running.Add($entry); $out.Add($entry)
        }
        $first = @($running | Sort-Object End)[0]
        $now = $first.End
        [void]$running.Remove($first)
    }
    , $out.ToArray()
}

function Format-E2eMatrixTable {
    <# The summary table: one row per run attempt (@{ Job; Group; Attempt; Exit; Verdict; Minutes; Run }), then the total. #>
    param([Parameter(Mandatory)][AllowEmptyCollection()][object[]]$Rows, [double]$WallMinutes)
    $fmt = '{0,-3} {1,-34} {2,-5} {3,-3} {4,-5} {5,-8} {6,7} {7}'
    [string]::Format([cultureinfo]::InvariantCulture, $fmt, '#', 'run', 'group', 'try', 'exit', 'verdict', 'minutes', 'folder')
    foreach ($r in $Rows) {
        $group = if ($r.Group) { $r.Group } else { 'pc' }
        [string]::Format([cultureinfo]::InvariantCulture, $fmt, $r.Job.Number, $r.Job.Label(), $group, $r.Attempt, $r.Exit, $r.Verdict,
            ('{0:0.0}' -f $r.Minutes), $r.Run)
    }
    $passed = @($Rows | Where-Object { $_.Exit -eq 0 }).Count
    $runs = @($Rows | ForEach-Object { $_.Job.Number } | Sort-Object -Unique).Count
    $sum = 0.0; foreach ($r in $Rows) { $sum += [double]$r.Minutes }
    [string]::Format([cultureinfo]::InvariantCulture, 'runs {0}, attempts {1}, passed {2}; run time {3:0.0} min, wall {4:0.0} min', $runs, $Rows.Count, $passed, $sum, $WallMinutes)
}

Export-ModuleMember -Function Get-E2eRunClass, New-E2eMatrixJobs, Select-E2eMatrixNext, Get-E2eMatrixSchedule, Format-E2eMatrixTable
