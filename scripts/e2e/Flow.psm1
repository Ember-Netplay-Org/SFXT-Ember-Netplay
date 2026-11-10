# The e2e flow language (scripts/e2e/flows/README.md) and its interpreter, without any process or file access: the
# interpreter talks to the world only through an E2eFlowIo, so tests/e2e/harness_test.ps1 drives it with a fake one and
# Invoke-E2e.ps1 with the live one (E2e.psm1). TEST_PLAN §5.3, BUILD_PLAN E2H.
#
# Every instance runs its own list of steps; one loop advances all of them in turn, so a host's `emit` can unblock a
# guest's launch or wait without threads. The first failed step stops the whole run: the other instances cannot get
# further without it, and the logs stay as they were at the failure.
Set-StrictMode -Version 3.0

# A press is acknowledged when the sidecar deletes press.txt (Match.cxx polls it every 15 frames, about 0.25 s). The
# limit covers loading screens, where the pad hook does not run for many seconds.
$script:PressAckMs = 30000
# An emit without a timeout: it waits for a line the instance prints soon after a wait that already passed.
$script:EmitDefaultMs = 60000
# Launching waits for the variables the instance's env needs (a guest's ticket from the host's emit).
$script:LaunchTimeoutMs = 180000
$script:Logs = 'sidecar', 'xlive', 'launcher', 'bridge', 'hub'

enum E2eStepKind { Launch; Wait; Expect; Press; Emit; Shot; Kill; Guard; StopAfter }

class E2eStep {
    [E2eStepKind]$Kind
    [string]$Log          # wait/emit/expect/guard: one of $script:Logs
    [string]$Pattern      # wait/emit: a .NET regex; ${name} is replaced by an emitted value (escaped)
    [int]$Count = 1       # wait xN / press xN / stop-after N
    [int]$TimeoutMs
    [string]$Mask         # press: hex mask as written, so ${name} may stand in for it
    [string]$Name         # emit: the variable; shot: the picture's name
    [string]$Source       # file:line, for messages
    [string]$Text         # the step as written

    [string] ToString() { return "$($this.Source): $($this.Text)" }
}

# The world as a flow sees it. Instances are numbered 0..n-1. The live class is E2eLiveIo in E2e.psm1.
class E2eFlowIo {
    # Lines appended to an instance's log since the last call (complete lines only).
    [string[]] ReadNewLines([int]$instance, [string]$log) { throw 'not implemented' }
    [bool] PressPending([int]$instance) { throw 'not implemented' }
    [void] WritePress([int]$instance, [string]$mask) { throw 'not implemented' }
    # Starts the instance once every variable its env needs is known; false = not yet.
    [bool] Launch([int]$instance, [hashtable]$vars) { throw 'not implemented' }
    [bool] Alive([int]$instance) { throw 'not implemented' }
    # Ends the instance on purpose (drop scenarios): the run must not count its exit as a crash.
    [void] Kill([int]$instance) { throw 'not implemented' }
    # Best effort: a missing window must not fail a run. Returns the file written, or $null.
    [string] Shot([int]$instance, [string]$name) { throw 'not implemented' }
    # How the last picture Shot returned was taken ('print', 'duplicate-blank', ...; Save-GameShot), or '' when unknown.
    # Step details show it after the path; nothing fails on it (the pictures are checked by hand).
    [string]$ShotHow = ''
    [long] NowMs() { throw 'not implemented' }
    [void] Sleep([int]$ms) { throw 'not implemented' }
    [void] Report([string]$line) { }
}

class E2eStepResult {
    [int]$Instance
    [string]$Step
    [string]$Status       # ok, failed
    [long]$Ms             # time the step took
    [string]$Detail
}

class E2eFlowState {
    [int]$Instance
    [E2eStep[]]$Steps
    [int]$Next
    [long]$StepStartMs = -1
    [bool]$PressWritten
    [int]$PressesDone
    [int]$Matched                         # wait xN: matches so far
    [hashtable]$Lines = @{}               # log -> List[string], everything read so far
    [hashtable]$Cursor = @{}              # log -> index of the first line a wait may still match
    [hashtable]$Floor = @{}               # log -> line count when the last press was written: waits match only after it
    [hashtable]$WaitCursor = @{}          # log -> index after the last line a wait or emit matched (0 before any)
    [bool]$Launched
    [bool]$Killed
    [string]$Failure
    [System.Collections.Generic.List[E2eStep]]$Guards = [System.Collections.Generic.List[E2eStep]]::new()
    [hashtable]$GuardChecked = @{}        # log -> lines the guards have looked at
}

# --- parsing -----------------------------------------------------------------------------------------------------

# Splits one flow line into steps (';' outside quotes) of tokens ('quoted' with '' for a quote, or bare). '#' outside
# quotes ends the line.
function Split-E2eFlowLine([string]$line) {
    $steps = [System.Collections.Generic.List[object]]::new()
    $tokens = [System.Collections.Generic.List[string]]::new()
    $i = 0
    while ($i -lt $line.Length) {
        $c = $line[$i]
        if ($c -eq '#') { break }
        if ([char]::IsWhiteSpace($c)) { $i++; continue }
        if ($c -eq ';') {
            if ($tokens.Count) { $steps.Add($tokens.ToArray()); $tokens.Clear() }
            $i++; continue
        }
        if ($c -eq "'") {
            $sb = [System.Text.StringBuilder]::new()
            $i++
            while ($true) {
                if ($i -ge $line.Length) { throw "unterminated quote" }
                if ($line[$i] -eq "'") {
                    if ($i + 1 -lt $line.Length -and $line[$i + 1] -eq "'") { [void]$sb.Append("'"); $i += 2; continue }
                    $i++; break
                }
                [void]$sb.Append($line[$i]); $i++
            }
            $tokens.Add($sb.ToString())
            continue
        }
        $start = $i
        while ($i -lt $line.Length -and -not [char]::IsWhiteSpace($line[$i]) -and $line[$i] -notin ';', '#') { $i++ }
        $tokens.Add($line.Substring($start, $i - $start))
    }
    if ($tokens.Count) { $steps.Add($tokens.ToArray()) }
    return , $steps.ToArray()
}

# '90s', '500ms', '2m' -> milliseconds; $null when the token is not a duration.
function ConvertFrom-E2eDuration([string]$token) {
    if ($token -notmatch '^(\d+)(ms|s|m)$') { return $null }
    $n = [long]$Matches[1]
    switch ($Matches[2]) { 'ms' { return $n } 's' { return $n * 1000 } 'm' { return $n * 60000 } }
}

function Test-E2eMask([string]$mask) { return $mask -match '^(0x[0-9a-fA-F]{1,8}|\$\{\w+\})$' }

function New-E2eStepFromTokens([string[]]$t, [string]$source, [string]$text) {
    $step = [E2eStep]@{ Source = $source; Text = $text }
    $verb = $t[0].ToLowerInvariant()
    $rest = @($t | Select-Object -Skip 1)
    $countToken = { param($tok) if ($tok -match '^x(\d+)$' -and [int]$Matches[1] -ge 1) { [int]$Matches[1] } }
    switch ($verb) {
        'wait' {
            # wait <log> <regex> [x<n>] <timeout>
            if ($rest.Count -notin 3, 4) { throw "wait needs <log> <regex> [x<n>] <timeout>" }
            $step.Kind = [E2eStepKind]::Wait
            $step.Log = $rest[0]; $step.Pattern = $rest[1]
            if ($rest.Count -eq 4) {
                $n = & $countToken $rest[2]
                if (-not $n) { throw "'$($rest[2])' is not a count (x1, x2, ...)" }
                $step.Count = $n
            }
            $ms = ConvertFrom-E2eDuration $rest[-1]
            if ($null -eq $ms) { throw "every wait needs a timeout (90s, 500ms, 2m), not '$($rest[-1])'" }
            $step.TimeoutMs = $ms
        }
        'expect' {
            # expect <log> <regex> <timeout>: anywhere in the log so far, and the cursor stays (order-free checks)
            if ($rest.Count -ne 3) { throw "expect needs <log> <regex> <timeout>" }
            $step.Kind = [E2eStepKind]::Expect
            $step.Log = $rest[0]; $step.Pattern = $rest[1]
            $ms = ConvertFrom-E2eDuration $rest[2]
            if ($null -eq $ms) { throw "every expect needs a timeout (90s, 500ms, 2m), not '$($rest[2])'" }
            $step.TimeoutMs = $ms
        }
        'emit' {
            # emit <name> <log> <regex with one group> [<timeout>]
            if ($rest.Count -notin 3, 4) { throw "emit needs <name> <log> <regex> [<timeout>]" }
            $step.Kind = [E2eStepKind]::Emit
            $step.Name = $rest[0]; $step.Log = $rest[1]; $step.Pattern = $rest[2]
            if ($step.Name -notmatch '^\w+$') { throw "'$($step.Name)' is not a variable name" }
            if ([regex]::new($step.Pattern).GetGroupNumbers().Count -lt 2) { throw "emit's regex needs a (group)" }
            $step.TimeoutMs = $script:EmitDefaultMs
            if ($rest.Count -eq 4) {
                $ms = ConvertFrom-E2eDuration $rest[3]
                if ($null -eq $ms) { throw "'$($rest[3])' is not a timeout" }
                $step.TimeoutMs = $ms
            }
        }
        'press' {
            # press <mask> [x<n>]
            if ($rest.Count -notin 1, 2) { throw "press needs <mask> [x<n>]" }
            if (-not (Test-E2eMask $rest[0])) { throw "'$($rest[0])' is not a hex mask (0x40)" }
            $step.Kind = [E2eStepKind]::Press
            $step.Mask = $rest[0]
            if ($rest.Count -eq 2) {
                $n = & $countToken $rest[1]
                if (-not $n) { throw "'$($rest[1])' is not a count (x1, x2, ...)" }
                $step.Count = $n
            }
            $step.TimeoutMs = $script:PressAckMs
        }
        'shot' {
            if ($rest.Count -ne 1 -or $rest[0] -notmatch '^[\w.-]+$') { throw "shot needs one name ([A-Za-z0-9_.-])" }
            $step.Kind = [E2eStepKind]::Shot
            $step.Name = $rest[0]
        }
        'kill' {
            if ($rest.Count) { throw "kill takes no arguments" }
            $step.Kind = [E2eStepKind]::Kill
        }
        'guard' {
            # guard <log> <regex>: from here on, a matching line (one logged earlier too) fails the run at once
            if ($rest.Count -ne 2) { throw "guard needs <log> <regex> (no timeout: it holds to the end)" }
            $step.Kind = [E2eStepKind]::Guard
            $step.Log = $rest[0]; $step.Pattern = $rest[1]
            if ($step.Pattern -match '\$\{\w+\}') { throw "a guard's regex takes no `${name}" }
        }
        'stop-after' {
            # stop-after <n>: a run of n battles (matrix.json cell matches) ends its flow here (Select-E2eFlowSteps)
            if ($rest.Count -ne 1 -or $rest[0] -notmatch '^[1-9]\d*$') { throw "stop-after needs a battle count (1, 2, ...)" }
            $step.Kind = [E2eStepKind]::StopAfter
            $step.Count = [int]$rest[0]
        }
        default { throw "unknown step '$($t[0])' (wait, expect, press, emit, shot, kill, guard, stop-after)" }
    }
    if ($step.Kind -in [E2eStepKind]::Wait, [E2eStepKind]::Expect, [E2eStepKind]::Emit, [E2eStepKind]::Guard) {
        if ($step.Log -notin $script:Logs) { throw "unknown log '$($step.Log)' (one of: $($script:Logs -join ', '))" }
        $probe = $step.Pattern -replace '\$\{\w+\}', 'x'   # a variable stands for an escaped literal
        try { [void][regex]::new($probe) } catch { throw "bad regex '$($step.Pattern)': $($_.Exception.GetBaseException().Message)" }
    }
    return $step
}

function ConvertFrom-E2eFlow {
    <# Parses flow text into steps. Errors name the file and line. #>
    param([Parameter(Mandatory)][AllowEmptyString()][string]$Text, [string]$Source = 'flow')
    $steps = [System.Collections.Generic.List[E2eStep]]::new()
    $n = 0
    foreach ($line in $Text -split "`r?`n") {
        $n++
        try { $parts = Split-E2eFlowLine $line } catch { throw "${Source}:${n}: $($_.Exception.Message)" }
        foreach ($tokens in $parts) {
            $text = ($tokens | ForEach-Object { if ($_ -match '[\s;#'']' -or $_ -eq '') { "'" + $_.Replace("'", "''") + "'" } else { $_ } }) -join ' '
            try { $steps.Add((New-E2eStepFromTokens $tokens "${Source}:${n}" $text)) }
            catch { throw "${Source}:${n}: $($_.Exception.Message)" }
        }
    }
    return , $steps.ToArray()
}

function Read-E2eFlowFile([Parameter(Mandatory)][string]$Path) {
    ConvertFrom-E2eFlow -Text (Get-Content -LiteralPath $Path -Raw) -Source (Split-Path $Path -Leaf)
}

function Select-E2eFlowSteps {
    <#
    One instance's steps for a run of -Battles battles: everything before the first `stop-after <Battles>`, without the
    stop-after steps. -Full (the scenario plays all the battles its flows have) keeps every step. A shorter run whose
    flows have no `stop-after <Battles>` throws: its flow would play on past what the verdict judges.
    #>
    param([Parameter(Mandatory)][AllowEmptyCollection()][E2eStep[]]$Steps, [Parameter(Mandatory)][int]$Battles, [switch]$Full, [string]$Source = 'the flows')
    $kept = [System.Collections.Generic.List[E2eStep]]::new()
    foreach ($s in $Steps) {
        if ($s.Kind -ne [E2eStepKind]::StopAfter) { $kept.Add($s); continue }
        if (-not $Full -and $s.Count -eq $Battles) { return , $kept.ToArray() }
    }
    if (-not $Full) { throw "$Source have no 'stop-after $Battles' step: a run of $Battles battle(s) would play on" }
    return , $kept.ToArray()
}

# --- running -----------------------------------------------------------------------------------------------------

# One run of every instance's flow: what the steps share.
class E2eFlowRun {
    [E2eFlowIo]$Io
    [hashtable]$Vars                       # emitted values, by name
    [string[]]$WantedVars                  # the variables some instance's env needs (for the launch timeout)
    [System.Collections.Generic.List[E2eStepResult]]$Results = [System.Collections.Generic.List[E2eStepResult]]::new()
}

# ${name} -> the emitted value (regex-escaped for patterns); $null while one of them is not known yet.
function Expand-E2eVars([string]$text, [hashtable]$vars, [bool]$escape) {
    foreach ($m in [regex]::Matches($text, '\$\{(\w+)\}')) { if (-not $vars.ContainsKey($m.Groups[1].Value)) { return $null } }
    $evaluator = {
        param($m)
        $value = [string]$vars[$m.Groups[1].Value]
        if ($escape) { [regex]::Escape($value) } else { $value }
    }.GetNewClosure()
    return [regex]::Replace($text, '\$\{(\w+)\}', $evaluator)
}

function New-E2eFlowState([int]$Instance, [E2eStep[]]$Steps) {
    $launch = [E2eStep]@{ Kind = [E2eStepKind]::Launch; TimeoutMs = $script:LaunchTimeoutMs; Source = "i$Instance"; Text = 'launch' }
    $state = [E2eFlowState]@{ Instance = $Instance; Steps = @($launch) + @($Steps) }
    foreach ($log in $script:Logs) {
        $state.Lines[$log] = [System.Collections.Generic.List[string]]::new(); $state.Cursor[$log] = 0; $state.Floor[$log] = 0; $state.WaitCursor[$log] = 0
        $state.GuardChecked[$log] = 0
    }
    return $state
}

# A picture in a step's detail: '<path> (<how>)', e.g. '...\03-lobby.png (print-blank)'.
function Format-E2eShot([E2eFlowIo]$io, [string]$file) {
    if ($io.ShotHow) { return "$file ($($io.ShotHow))" } else { return $file }
}

function Set-E2eStepFailed([E2eFlowState]$s, [E2eFlowRun]$run, [E2eStep]$step, [long]$elapsed, [string]$why) {
    $s.Failure = "$step -> $why"
    $shot = if ($s.Launched -and -not $s.Killed) { $run.Io.Shot($s.Instance, ('fail-' + ($step.Source -replace '[^\w.-]', '_'))) } else { $null }
    $detail = if ($shot) { "$why (shot $(Format-E2eShot $run.Io $shot))" } else { $why }
    $run.Results.Add([E2eStepResult]@{ Instance = $s.Instance; Step = $step.ToString(); Status = 'failed'; Ms = $elapsed; Detail = $detail })
    $run.Io.Report([string]::Format([cultureinfo]::InvariantCulture, 'i{0} FAIL {1,6:0.0}s {2}: {3}', $s.Instance, ($elapsed / 1000), $step, $detail))
}

# Wait and emit: the first match after the log's cursor (xN: the Nth). The cursor then moves past it, so steps on one
# log match in order (a rematch's second XSessionStart is a new line, not the first one again). Writing a press moves
# every log's cursor to its end (Set-E2ePressFloor), so a wait after a press needs a line logged after that press: a
# line from before it (a transition the press was meant to cause, logged earlier for another reason) does not count.
function Find-E2eMatch([E2eFlowState]$s, [E2eStep]$step, [string]$pattern) {
    $lines = $s.Lines[$step.Log]
    $rx = [regex]::new($pattern)
    $need = if ($step.Kind -eq [E2eStepKind]::Wait) { $step.Count } else { 1 }
    for ($i = $s.Cursor[$step.Log]; $i -lt $lines.Count; $i++) {
        $m = $rx.Match($lines[$i])
        if (-not $m.Success) { continue }
        $s.Cursor[$step.Log] = $i + 1
        $s.WaitCursor[$step.Log] = $i + 1
        $s.Matched++
        if ($s.Matched -ge $need) { return $m }
    }
    $s.Cursor[$step.Log] = $lines.Count
    return $null
}

function Read-E2eNewLines([E2eFlowState]$s, [E2eFlowIo]$io) {
    foreach ($log in $script:Logs) { foreach ($l in $io.ReadNewLines($s.Instance, $log)) { $s.Lines[$log].Add($l) } }
}

# The press has just been written. What the logs hold now was logged before the game could take it: the sidecar takes
# a press on its 15-frame poll and a transition it causes comes frames later. The IO's last look is taken first (a
# remote instance reads its logs in the same round trip as the write, before it), so nothing logged before the press
# reaches a later wait.
function Set-E2ePressFloor([E2eFlowState]$s, [E2eFlowIo]$io) {
    Read-E2eNewLines $s $io
    foreach ($log in $script:Logs) {
        $s.Floor[$log] = $s.Lines[$log].Count
        if ($s.Cursor[$log] -lt $s.Floor[$log]) { $s.Cursor[$log] = $s.Floor[$log] }
    }
}

# For a timed-out wait: how many lines before the last press match, which no longer count (the usual cause of a flow
# that passed on stale lines before the floor existed). It counts from the last line a wait or emit matched on that
# log: lines an earlier step used are not stale, only the ones the press skipped.
function Get-E2eStaleMatches([E2eFlowState]$s, [E2eStep]$step, [string]$pattern) {
    $rx = [regex]::new($pattern)
    $lines = $s.Lines[$step.Log]
    $n = 0
    for ($i = $s.WaitCursor[$step.Log]; $i -lt $s.Floor[$step.Log]; $i++) { if ($rx.IsMatch($lines[$i])) { $n++ } }
    return $n
}

# The first guard whose regex matches a line its log gained since the last look (or any line, for a new guard):
# @{ Guard; Line }, else $null.
function Find-E2eGuardHit([E2eFlowState]$s) {
    if (-not $s.Guards.Count) { return $null }
    $hit = $null
    foreach ($log in @($s.Guards | ForEach-Object Log | Sort-Object -Unique)) {
        $lines = $s.Lines[$log]
        $from = $s.GuardChecked[$log]
        $s.GuardChecked[$log] = $lines.Count
        if ($hit) { continue }
        for ($i = $from; $i -lt $lines.Count -and -not $hit; $i++) {
            foreach ($g in $s.Guards) {
                if ($g.Log -eq $log -and [regex]::IsMatch($lines[$i], $g.Pattern)) { $hit = @{ Guard = $g; Line = $lines[$i] }; break }
            }
        }
    }
    return $hit
}

# Advances one instance by at most one step. Returns $true when something happened (so the loop does not sleep).
function Step-E2eFlow([E2eFlowState]$s, [E2eFlowRun]$run) {
    if ($s.Failure -or $s.Next -ge $s.Steps.Count) { return $false }
    $io = $run.Io
    $step = $s.Steps[$s.Next]
    $now = $io.NowMs()
    if ($s.StepStartMs -lt 0) { $s.StepStartMs = $now }
    $elapsed = $now - $s.StepStartMs

    if ($s.Launched -and -not $s.Killed) {
        Read-E2eNewLines $s $io
        # A guard's line decides the run: no step after it can make the verdict pass, so nothing waits for one.
        $hit = Find-E2eGuardHit $s
        if ($hit) { Set-E2eStepFailed $s $run $hit.Guard $elapsed "the log has '$($hit.Line)' (while on $step)"; return $true }
        if (-not $io.Alive($s.Instance)) { Set-E2eStepFailed $s $run $step $elapsed 'the game exited'; return $true }
    }

    $done = $false
    $detail = ''
    switch ($step.Kind) {
        ([E2eStepKind]::Launch) {
            $done = $io.Launch($s.Instance, $run.Vars)
            if ($done) { $s.Launched = $true }
        }
        { $_ -eq [E2eStepKind]::Wait -or $_ -eq [E2eStepKind]::Emit } {
            $pattern = Expand-E2eVars $step.Pattern $run.Vars $true
            if ($null -eq $pattern) { break }
            $m = Find-E2eMatch $s $step $pattern
            if (-not $m) { break }
            $done = $true
            if ($step.Kind -eq [E2eStepKind]::Emit) {
                $run.Vars[$step.Name] = $m.Groups[1].Value
                $detail = "$($step.Name)=$($m.Groups[1].Value)"
            } else {
                $detail = $m.Value
            }
        }
        ([E2eStepKind]::Expect) {
            $pattern = Expand-E2eVars $step.Pattern $run.Vars $true
            if ($null -eq $pattern) { break }
            $rx = [regex]::new($pattern)
            $hit = @($s.Lines[$step.Log] | Where-Object { $rx.IsMatch($_) }) | Select-Object -First 1
            if ($hit) { $done = $true; $detail = $hit }
        }
        ([E2eStepKind]::Press) {
            # The deletion of press.txt is the acknowledgement: never overwrite a press the sidecar has not taken.
            $pending = $io.PressPending($s.Instance)
            if ($s.PressWritten -and -not $pending) {
                $s.PressWritten = $false
                $s.PressesDone++
                if ($s.PressesDone -ge $step.Count) { $done = $true; break }
                $s.StepStartMs = $now   # each press of an xN gets the whole timeout
                $elapsed = 0
            }
            if (-not $s.PressWritten -and -not $pending) {
                $mask = Expand-E2eVars $step.Mask $run.Vars $false
                if ($null -ne $mask) { $io.WritePress($s.Instance, $mask); $s.PressWritten = $true; Set-E2ePressFloor $s $io }
            }
        }
        ([E2eStepKind]::Shot) {
            $file = $io.Shot($s.Instance, $step.Name)
            $detail = if ($file) { Format-E2eShot $io $file } else { 'no picture (window not found)' }
            $done = $true
        }
        ([E2eStepKind]::Kill) {
            $io.Kill($s.Instance)
            $s.Killed = $true
            $done = $true
        }
        ([E2eStepKind]::Guard) {
            # Held from here to the end of the run; the lines read so far are checked on the next look.
            $s.Guards.Add($step)
            $s.GuardChecked[$step.Log] = 0
            $done = $true
        }
        ([E2eStepKind]::StopAfter) {
            # Left in a full run's steps (Select-E2eFlowSteps -Full drops them): nothing to do.
            $done = $true
        }
    }

    if ($done) {
        $run.Results.Add([E2eStepResult]@{ Instance = $s.Instance; Step = $step.ToString(); Status = 'ok'; Ms = $elapsed; Detail = $detail })
        $io.Report([string]::Format([cultureinfo]::InvariantCulture, 'i{0} ok   {1,6:0.0}s {2}', $s.Instance, ($elapsed / 1000), $step))
        $s.Next++
        $s.StepStartMs = -1
        $s.Matched = 0
        $s.PressesDone = 0
        return $true
    }
    if ($elapsed -lt $step.TimeoutMs) { return $false }
    $why = switch ($step.Kind) {
        ([E2eStepKind]::Launch) { 'its env still needs ' + ((@($run.WantedVars | Where-Object { -not $run.Vars.ContainsKey($_) }) | ForEach-Object { "`${$_}" }) -join ', ') }
        ([E2eStepKind]::Press) { 'press.txt was not taken (the sidecar reads it when SFXT_PRESS=1)' }
        default {
            $pattern = Expand-E2eVars $step.Pattern $run.Vars $true
            if ($null -eq $pattern) { 'a variable it uses was never emitted' }
            else {
                $text = "matched $($s.Matched) of $($step.Count)"
                $stale = if ($step.Kind -ne [E2eStepKind]::Expect) { Get-E2eStaleMatches $s $step $pattern } else { 0 }
                if ($stale) { $text += " after the last press ($stale matching line(s) before it do not count)" }
                $text
            }
        }
    }
    Set-E2eStepFailed $s $run $step $elapsed "timed out after $([int]($elapsed / 1000)) s: $why"
    return $true
}

function Invoke-E2eFlows {
    <#
    Runs every instance's steps to the end, or until one fails. Each instance first gets a launch step. Returns
    @{ passed; failure; results = E2eStepResult[]; vars }.
    #>
    param(
        [Parameter(Mandatory)][object[]]$Flows,        # one E2eStep[] per instance
        [Parameter(Mandatory)][E2eFlowIo]$Io,
        [hashtable]$Vars = @{},
        [string[]]$WantedVars = @(),
        [int]$PollMs = 250
    )
    $run = [E2eFlowRun]@{ Io = $Io; Vars = $Vars; WantedVars = $WantedVars }
    $states = @(for ($i = 0; $i -lt $Flows.Count; $i++) { New-E2eFlowState $i ([E2eStep[]]$Flows[$i]) })
    while ($true) {
        $moved = $false
        foreach ($s in $states) { if (Step-E2eFlow $s $run) { $moved = $true } }
        $failed = @($states | Where-Object Failure)
        if ($failed) { return @{ passed = $false; failure = $failed[0].Failure; results = $run.Results.ToArray(); vars = $Vars } }
        if (-not @($states | Where-Object { $_.Next -lt $_.Steps.Count })) { break }
        if (-not $moved) { $Io.Sleep($PollMs) }
    }
    return @{ passed = $true; failure = $null; results = $run.Results.ToArray(); vars = $Vars }
}

Export-ModuleMember -Function ConvertFrom-E2eFlow, Read-E2eFlowFile, Select-E2eFlowSteps, ConvertFrom-E2eDuration, Invoke-E2eFlows