# The e2e verdict: a pure function of an e2e run's logs (BUILD_PLAN I10) and of the cell it ran (TEST_PLAN §4.3),
# like SF4 Ember's soak_verdict. Reading files is kept apart (Read-E2eRun) so the tests feed it fixture logs.
#
# Status: "fail" when a gate check fails; else "invalid" when the run did not measure what the cell is for (an
# impaired GGPO cell with no rollback, unless the measured ping fits the battle's delay); else "pass". Info checks are
# printed and never decide.
Set-StrictMode -Version 3.0

# 60 Hz battle frames.
$script:FrameMs = 1000.0 / 60
# TEST_PLAN §4.3 bounds.
$script:MaxRollbackDepth = 8
$script:FinalsCoverage = 0.95           # share of the Fight frames/10 with a final checksum in a fighting peer's log
$script:SumEvery = 10                   # the sidecar takes a sum every 10th frame (Sidecar.cxx kSumEvery), in Fight only
$script:HeldShare = 0.005               # held frames allowed outside an expect-held cell
$script:HeldGraceFrames = 120           # the first battle frames, where GGPO still settles, are not counted
$script:HeldSlackFrames = 6             # L + J above d + this means the cell expects held frames
$script:SlowFrameMs = 50                # above this outside loading: a warning (four instances share one GPU)
$script:WallFactor = 1.5                # wall time against the unimpaired run, 2.5 when held frames are expected
$script:WallFactorHeld = 2.5
$script:StatsTolerance = 0.10           # the bridge's measured delay and loss against the model
$script:StatsDelayFloorMs = 1.0         # below this a 10 % band is under the bridge's timer resolution
# GGPO_EVENTCODE_DISCONNECTED_FROM_PEER (ggponet.h); Sidecar.cxx logs events as "ggpo: event <code>".
$script:GgpoDisconnected = 1004

class E2eSummary {
    [int]$Rollbacks; [int]$Deepest; [int]$Replayed; [int]$Held; [int]$Refused; [int]$Finals
    [int]$Desync = -1                   # the first desynced frame, -1 = none
    [double]$SlowestMs; [int]$Ch3Inputs
}

# One battle as one instance logged it: the lines from its start line up to the next battle's.
class E2eBattle {
    [int]$Number
    [bool]$Started; [int]$Members; [int[]]$Machines = @(); [int[]]$Spectators = @(); [int]$Delay = -1; [string]$Netcode = ''
    [bool]$Over; [int]$Frames; [int]$RoundsA; [int]$RoundsB; [int]$Winner
    [E2eSummary]$Summary
    [System.Collections.Generic.SortedDictionary[int, string]]$Finals = [System.Collections.Generic.SortedDictionary[int, string]]::new()
    [System.Collections.Generic.HashSet[string]]$SumKeys = [System.Collections.Generic.HashSet[string]]::new()   # I8 keys of its finals
    # GGPO frame -> in the Fight scene from there on, from the sidecar's "scene: frame <f> -> <class>" lines. A line
    # logged after a rollback (a resimulation passes the transition again) replaces every later one: what the frames
    # after it were in the end.
    [System.Collections.Generic.SortedDictionary[int, bool]]$Scenes = [System.Collections.Generic.SortedDictionary[int, bool]]::new()
    [System.Collections.Generic.List[string]]$Desyncs = [System.Collections.Generic.List[string]]::new()
    [int]$Disconnects
    [System.Collections.Generic.List[string]]$PlanInvalid = [System.Collections.Generic.List[string]]::new()
    [int]$PlanMissing
    [string]$Cancelled = ''             # "net: online battle <n> cancelled (<why>)": no GGPO session, the battle did not run
    [int]$PingMs = -1                   # the worst round trip measured: "netplay: online battle <n>: ... worst ping", "net: 15 s: ping a..b ms"

    [string] Result() { return "rounds $($this.RoundsA)-$($this.RoundsB) winner $($this.Winner)" }

    [void] AddFinal([int]$frame, [string]$sum, [string]$key) {
        $sum = $sum.ToLowerInvariant()
        if ($key) { [void]$this.SumKeys.Add($key) }
        if ($this.Finals.ContainsKey($frame) -and $this.Finals[$frame] -ne $sum) {
            $this.Desyncs.Add("final frame $frame logged twice: $($this.Finals[$frame]) then $sum")
        }
        $this.Finals[$frame] = $sum
    }

    [void] AddScene([int]$frame, [bool]$fight) {
        foreach ($later in @($this.Scenes.Keys | Where-Object { $_ -ge $frame })) { [void]$this.Scenes.Remove($later) }
        $this.Scenes[$frame] = $fight
    }

    # The frames up to $last the sidecar takes a final sum on: every 10th one in Fight. -1 when no scene line was
    # logged (an older sidecar, or a spectator: it saves no GGPO state).
    [int] SumFramesWanted([int]$last) {
        if (-not $this.Scenes.Count) { return -1 }
        $n = 0
        $starts = @($this.Scenes.Keys)
        for ($i = 0; $i -lt $starts.Count; $i++) {
            if (-not $this.Scenes[$starts[$i]]) { continue }
            $from = [math]::Max(0, $starts[$i])
            $to = if ($i + 1 -lt $starts.Count) { [math]::Min($starts[$i + 1] - 1, $last) } else { $last }
            if ($to -lt $from) { continue }
            # Multiples of SumEvery in [from, to].
            $n += [math]::Floor($to / $script:SumEvery) - [math]::Ceiling($from / $script:SumEvery) + 1
        }
        return $n
    }
}

class E2eBridgeStats { [long]$Sent; [long]$Dropped; [double]$DelayedMsMean; [string]$Source; [string]$Origin = '*' }   # Origin: the seat of the bridge, '*' = the hub

class E2eInstance {
    [int]$Index
    [int]$Seat = -1                     # from "online: seat", else the plan's
    [System.Collections.Generic.SortedDictionary[int, E2eBattle]]$Battles = [System.Collections.Generic.SortedDictionary[int, E2eBattle]]::new()
    [E2eBattle]$Outside = [E2eBattle]@{ Number = 0 }   # lines before the first battle
    [int]$SessionStarts
    [int[]]$ModifyLines = @()           # xlive.log line numbers of XSessionModify
    # xlive's "traffic ... ch3_inputs <n>" lines (I10, every 10 s): how many there were and the last count. The count
    # runs over the process (Sockets.cxx), so it is the ch3 kind-1 records sent up to that line (D21).
    [int]$TrafficLines
    [long]$Ch3Inputs = -1
    [E2eBridgeStats]$Bridge
    # From the harness (results.json).
    [bool]$Dropped                      # killed on purpose by the flow
    [int]$DropXliveMark = -1            # xlive.log line count when another instance was dropped
    [bool]$ExitedEarly
    [string]$ExitDetail = ''
    [string[]]$Dumps = @()
    [hashtable]$BattleSeconds = @{}     # battle number -> wall seconds from start to over

    [E2eBattle] Battle([int]$n) {
        if (-not $this.Battles.ContainsKey($n)) { $this.Battles[$n] = [E2eBattle]@{ Number = $n } }
        return $this.Battles[$n]
    }
    [bool] Spectates([E2eBattle]$b) { return $this.Seat -ge 0 -and $b.Spectators -contains $this.Seat }
}

# One I7 rule as the origin bridge applies it.
class E2eLinkRule {
    [string]$Origin = '*'               # the seat whose bridge applies it ('*' = the hub, for every member)
    [string]$Target = '*'
    [string]$Class = 'all'
    [double]$DelayMs; [double]$JitterMs; [double]$LossPct; [int]$DropEvery; [bool]$Outage

    [bool] Covers([int]$from, [int]$to, [string[]]$classes) {
        return ($this.Origin -eq '*' -or [int]$this.Origin -eq $from) -and ($this.Target -eq '*' -or [int]$this.Target -eq $to) -and
            $this.Class -in $classes
    }
    [bool] Impairs() { return $this.DelayMs -gt 0 -or $this.JitterMs -gt 0 -or $this.LossPct -gt 0 -or $this.DropEvery -gt 0 -or $this.Outage }
}

class E2eCell {
    [string]$Scenario; [string]$Name
    [int]$Battles                       # matches every instance must finish
    [bool]$ExpectHeld                   # held frames allowed (the matrix's --expect-held rows)
    [int]$DropInstance = -1             # the instance a drop scenario kills
    [int]$DropBattle                    # the battle it dies in: that one and later need no "over"
    [bool]$DropLobby                    # the others must get back to the lobby (their session is modified again)
    [E2eLinkRule[]]$Rules = @()
    [double]$BaselineSeconds            # the unimpaired run's battle wall time, 0 = unknown
}

class E2eCheck {
    [string]$Name; [string]$Measured; [string]$Limit; [bool]$Ok
    [string]$Kind = 'gate'              # gate, validity, info
}

# --- parsing -----------------------------------------------------------------------------------------------------

function Get-SeatList([string]$token) { , [int[]]@([regex]::Matches($token, '\d+') | ForEach-Object { [int]$_.Value }) }

# I7's grammar exactly as the bridge's parser (impair.rs) takes it: only spaces are trimmed, never tabs.
function Get-ImpairUnsigned([string]$Text, [long]$Max) {
    if ($Text -cnotmatch '^[0-9]{1,10}$') { return $null }
    $v = [long]$Text
    if ($v -gt $Max) { return $null }
    return $v
}

function ConvertFrom-E2eImpair {
    <# Parses an I7 config into rules. -Origin is the seat whose bridge runs it ('*' for the hub). #>
    param([AllowEmptyString()][string]$Config, [string]$Origin = '*')
    $rules = [System.Collections.Generic.List[E2eLinkRule]]::new()
    if (-not $Config.Trim(' ')) { return , $rules.ToArray() }
    foreach ($text in $Config.Split(';')) {
        $text = $text.Trim(' ')
        $colon = $text.IndexOf(':')
        if ($colon -lt 0) { throw "impair rule '$text': needs <seat|*>:<key=value,...>" }
        $target = $text.Substring(0, $colon).Trim(' ')
        if ($target -cnotmatch '^(\*|[0-5])$') { throw "impair rule '$text': bad target '$target'" }
        $rule = [E2eLinkRule]@{ Origin = $Origin; Target = $target }
        $seen = @()
        foreach ($kv in $text.Substring($colon + 1).Split(',')) {
            $kv = $kv.Trim(' ')
            $eq = $kv.IndexOf('=')
            if ($eq -lt 0) { throw "impair rule '$text': '$kv' is not key=value" }
            $k = $kv.Substring(0, $eq).Trim(' '); $v = $kv.Substring($eq + 1).Trim(' ')
            if ($k -cnotin 'class', 'delay', 'jitter', 'loss', 'drop_every', 'outage') { throw "impair rule '$text': unknown key '$k'" }
            if ($k -ne 'outage' -and $k -cin $seen) { throw "impair rule '$text': '$k' given twice" }
            $seen += $k
            $bad = "impair rule '$text': bad value for '$k': '$v'"
            switch -CaseSensitive ($k) {
                'class' { if ($v -cnotin 'vdp', 'udp', 'ggpo', 'tcp', 'all') { throw $bad }; $rule.Class = $v }
                'delay' { $n = Get-ImpairUnsigned $v 60000; if ($null -eq $n) { throw $bad }; $rule.DelayMs = $n }
                'jitter' { $n = Get-ImpairUnsigned $v 60000; if ($null -eq $n) { throw $bad }; $rule.JitterMs = $n }
                'loss' {
                    if ($v -cnotmatch '^[0-9]{1,10}(\.[0-9]{1,4})?$' -or [double]$v -gt 100) { throw $bad }
                    $rule.LossPct = [double]$v
                }
                'drop_every' { $n = Get-ImpairUnsigned $v 1000000; if ($null -eq $n) { throw $bad }; $rule.DropEvery = [int]$n }
                'outage' {
                    $at, $len = $v.Split('+', 2)
                    $day = 24 * 60 * 60 * 1000
                    $atMs = Get-ImpairUnsigned $at $day; $lenMs = Get-ImpairUnsigned $len $day
                    if ($null -eq $atMs -or $null -eq $lenMs -or $lenMs -eq 0) { throw "impair rule '$text': outage=<at_ms>+<len_ms>, len_ms > 0" }
                    $rule.Outage = $true
                }
            }
        }
        $rules.Add($rule)
    }
    return , $rules.ToArray()
}

function ConvertFrom-E2eSidecarLog {
    <# Groups a sidecar log (sfxt.log) into battles. #>
    param([Parameter(Mandatory)][int]$Index, [AllowEmptyCollection()][string[]]$Lines = @(), [int]$Seat = -1)
    $inst = [E2eInstance]@{ Index = $Index; Seat = $Seat }
    $current = $inst.Outside
    foreach ($line in $Lines) {
        if ($line -match '^e2e: battle (\d+) start: members (\d+) machines (\S*) spectators (\S*) delay (-?\d+) netcode (\S+)') {
            $current = $inst.Battle([int]$Matches[1])
            $current.Started = $true; $current.Members = [int]$Matches[2]
            $current.Machines = Get-SeatList $Matches[3]; $current.Spectators = Get-SeatList $Matches[4]
            $current.Delay = [int]$Matches[5]; $current.Netcode = $Matches[6]
        } elseif ($line -match '^e2e: battle (\d+) over: frames (\d+) rounds (\d+)-(\d+) winner (-?\d+)') {
            $b = $inst.Battle([int]$Matches[1])
            $b.Over = $true; $b.Frames = [int]$Matches[2]; $b.RoundsA = [int]$Matches[3]; $b.RoundsB = [int]$Matches[4]
            $b.Winner = [int]$Matches[5]
        } elseif ($line -match '^e2e: battle (\d+) summary (\{.*\})\s*$') {
            $j = $Matches[2] | ConvertFrom-Json -AsHashtable
            $inst.Battle([int]$Matches[1]).Summary = [E2eSummary]@{
                Rollbacks = $j['rollbacks']; Deepest = $j['deepest']; Replayed = $j['replayed']; Held = $j['held']; Refused = $j['refused']
                Finals = $j['finals']; Desync = if ($null -ne $j['desync']) { $j['desync'] } else { -1 }
                SlowestMs = $j['slowest_ms']; Ch3Inputs = $j['ch3_inputs']
            }
        } elseif ($line -match '^net: final sum (\S+) (\d+) ([0-9a-fA-F]{1,8})\b') {
            # I8's sum line as it went out: "sum <key> <frame> <checksum>", key <GGPO host seat>.<its battle n> (the
            # legacy pair's key is its session number alone).
            $current.AddFinal([int]$Matches[2], $Matches[3], $Matches[1])
        } elseif ($line -match '^net: final frame (\d+) checksum ([0-9a-fA-F]+)') {
            $current.AddFinal([int]$Matches[1], $Matches[2], '')   # the sidecar before the I8 key (TEST_PLAN §3.5)
        } elseif ($line -match '^scene: frame (-?\d+) -> (\S+)') {
            $current.AddScene([int]$Matches[1], $Matches[2].Contains('?AVFight@Main@Flow@Battle@'))
        } elseif ($line -match '^net: online battle (\d+) cancelled \(([^)]*)\)') {
            # Logged before the battle's start line (a cancelled battle logs that at its end): by its number.
            $inst.Battle([int]$Matches[1]).Cancelled = $Matches[2]
        } elseif ($line -match '^DESYNC:' -or $line -match '^ggpo: CHECKSUM MISMATCH') {
            # "net: desync with seat" is not counted: the same mismatch always logs a DESYNC: line too (Sidecar.cxx
            # FinalizeOnlineChecksums calls Desync()), or one was logged earlier in the battle.
            $current.Desyncs.Add($line)
        } elseif ($line -match '^ggpo: event (\d+)') {
            if ([int]$Matches[1] -eq $script:GgpoDisconnected) { $current.Disconnects++ }
        } elseif ($line -match '^netplay: online battle (\d+): .*\bworst ping (-?\d+) ms') {
            # Logged before the battle's start line, at the delay choice: by its number.
            $b = $inst.Battle([int]$Matches[1]); $b.PingMs = [math]::Max($b.PingMs, [int]$Matches[2])
        } elseif ($line -match '^net: 15 s: ping -?\d+\.\.(-?\d+) ms') {
            $current.PingMs = [math]::Max($current.PingMs, [int]$Matches[1])
        } elseif ($line -match '^net: battle plan invalid\s*(.*)') {
            $current.PlanInvalid.Add($Matches[1])
        } elseif ($line -match '^net: member \d+ missing from battle plan') {
            $current.PlanMissing++
        } elseif ($line -match '^online: seat (\d+) gen \d+') {
            $inst.Seat = [int]$Matches[1]
        }
    }
    return $inst
}

function Add-E2eXliveLog {
    <# Adds what the verdict needs from xlive.log: session starts, the XSessionModify line numbers and the ch3 count. #>
    param([Parameter(Mandatory)][E2eInstance]$Instance, [AllowEmptyCollection()][string[]]$Lines = @())
    $modify = [System.Collections.Generic.List[int]]::new()
    for ($i = 0; $i -lt $Lines.Count; $i++) {
        if ($Lines[$i] -match 'xlive: XSessionStart\b') { $Instance.SessionStarts++ }
        elseif ($Lines[$i] -match 'xlive: XSessionModify\b') { $modify.Add($i) }
        elseif ($Lines[$i] -match 'xlive: traffic tcp_tx \d+ tcp_rx \d+ vdp_tx \d+ vdp_rx \d+ ch3_inputs (\d+)') {
            $Instance.TrafficLines++
            $Instance.Ch3Inputs = [math]::Max($Instance.Ch3Inputs, [long]$Matches[1])
        }
    }
    $Instance.ModifyLines = $modify.ToArray()
}

function ConvertFrom-E2eBridgeLog {
    <# The bridge's STATS line (I5, printed at exit), or $null. #>
    param([AllowEmptyCollection()][string[]]$Lines = @(), [string]$Source = 'bridge', [string]$Origin = '*')
    $line = @($Lines | Where-Object { $_ -match '^STATS sent \d+ dropped \d+ delayed_ms_mean' }) | Select-Object -Last 1
    if (-not $line -or $line -notmatch '^STATS sent (\d+) dropped (\d+) delayed_ms_mean ([0-9.]+)') { return $null }
    [E2eBridgeStats]@{ Sent = [long]$Matches[1]; Dropped = [long]$Matches[2]; DelayedMsMean = [double]$Matches[3]; Source = $Source; Origin = $Origin }
}

# --- the criteria ------------------------------------------------------------------------------------------------

# L and J of TEST_PLAN §4.3 for one instance: the worst one-way delay and jitter, in frames, over its links to the
# other members, counting only the rules that touch the battle's traffic.
# Every online battle runs on GGPO (its packets are the bridge's ggpo class).
# -Inbound: only what reaches this instance late (the others' inputs to it): what makes it roll back. A one-way rule
# (hub-1way-100: seat 0 -> seat 1) delays nothing seat 0 receives, so seat 0 has no rollback to do.
function Get-E2eLinkFrames([E2eCell]$cell, [E2eInstance]$inst, [int[]]$otherSeats, [switch]$Inbound) {
    $classes = 'all', 'ggpo'
    $delay = 0.0; $jitter = 0.0; $loss = 0.0
    foreach ($r in $cell.Rules) {
        foreach ($o in $otherSeats) {
            if ((-not $Inbound -and $r.Covers($inst.Seat, $o, $classes)) -or $r.Covers($o, $inst.Seat, $classes)) {
                $delay = [math]::Max($delay, $r.DelayMs); $jitter = [math]::Max($jitter, $r.JitterMs); $loss = [math]::Max($loss, $r.LossPct)
            }
        }
    }
    @{ L = [int][math]::Ceiling($delay / $script:FrameMs); J = [int][math]::Ceiling($jitter / $script:FrameMs); LossBump = [int]($loss -gt 0) }
}

# verdict.json is read by machines: numbers with a '.' whatever the PC's culture.
function Format-Inv([string]$format) { [string]::Format([cultureinfo]::InvariantCulture, $format, [object[]]$args) }

function New-E2eCheck([string]$name, $measured, $limit, [bool]$ok, [string]$kind = 'gate') {
    [E2eCheck]@{ Name = $name; Measured = [string]$measured; Limit = [string]$limit; Ok = $ok; Kind = $kind }
}

# The battles an instance must finish: all of the cell's, or the ones before the drop.
function Get-E2eExpectedBattles([E2eCell]$cell) {
    $last = if ($cell.DropInstance -ge 0) { $cell.DropBattle - 1 } else { $cell.Battles }
    if ($last -lt 1) { return , [int[]]@() }
    , [int[]](1..$last)
}

function Get-E2eDesyncChecks([E2eCell]$cell, [E2eInstance[]]$instances) {
    foreach ($inst in $instances) {
        $lines = @($inst.Outside.Desyncs) + @($inst.Battles.Values | ForEach-Object { $_.Desyncs })
        $summaries = @($inst.Battles.Values | Where-Object { $_.Summary -and $_.Summary.Desync -ge 0 })
        $n = $lines.Count + $summaries.Count
        $first = if ($lines) { $lines[0] } elseif ($summaries) { "battle $($summaries[0].Number) summary desync $($summaries[0].Summary.Desync)" } else { '' }
        New-E2eCheck "i$($inst.Index) desync" ($(if ($n) { "$n ($first)" } else { 0 })) 0 ($n -eq 0)
    }
    $numbers = @($instances | ForEach-Object { $_.Battles.Keys }) | Sort-Object -Unique
    foreach ($b in $numbers) {
        $logged = @($instances | Where-Object { $_.Battles.ContainsKey($b) } | ForEach-Object { $_.Battles[$b] })
        if ($logged.Count -lt 2) { continue }
        # The finals are compared by battle number and frame: the same I8 key on every instance proves the numbers
        # name the same battle (each instance counts its own).
        $keys = @($logged | Where-Object { $_.SumKeys.Count } | ForEach-Object { (@($_.SumKeys) | Sort-Object) -join '+' } | Sort-Object -Unique)
        if ($keys) { New-E2eCheck "battle $b sum key" ($keys -join ' / ') 'one key' ($keys.Count -eq 1) }
        $values = @{}
        foreach ($battle in $logged) {
            foreach ($p in $battle.Finals.GetEnumerator()) {
                if (-not $values.ContainsKey($p.Key)) { $values[$p.Key] = [System.Collections.Generic.HashSet[string]]::new() }
                [void]$values[$p.Key].Add($p.Value)
            }
        }
        if (-not $values.Count) { continue }
        $conflicts = @($values.GetEnumerator() | Where-Object { $_.Value.Count -gt 1 } | ForEach-Object Key | Sort-Object)
        $what = if ($conflicts) { "$($conflicts.Count) of $($values.Count) (first $($conflicts[0]))" } else { "0 of $($values.Count)" }
        New-E2eCheck "battle $b finals agree" $what '0 differing frames' ($conflicts.Count -eq 0)
    }
}

function Get-E2eCompletionChecks([E2eCell]$cell, [E2eInstance[]]$instances) {
    $expected = Get-E2eExpectedBattles $cell
    foreach ($inst in $instances) {
        $missing = @($expected | Where-Object { -not ($inst.Battles.ContainsKey($_) -and $inst.Battles[$_].Over) })
        $measured = "over for $($expected.Count - $missing.Count) of $($expected.Count)" + $(if ($missing) { " (missing $($missing -join ','))" } else { '' })
        New-E2eCheck "i$($inst.Index) completion" $measured "$($expected.Count) battles over" ($missing.Count -eq 0)
    }
    foreach ($b in $expected) {
        $results = @($instances | Where-Object { $_.Battles.ContainsKey($b) -and $_.Battles[$b].Over } | ForEach-Object { $_.Battles[$b].Result() } | Sort-Object -Unique)
        if ($results.Count -gt 1) { New-E2eCheck "battle $b same result" ($results -join ' / ') 'one result' $false }
        elseif ($results.Count -eq 1) { New-E2eCheck "battle $b same result" $results[0] 'one result' $true }
    }
    if ($cell.BaselineSeconds -gt 0) {
        $factor = if ($cell.ExpectHeld) { $script:WallFactorHeld } else { $script:WallFactor }
        foreach ($inst in $instances) {
            foreach ($p in $inst.BattleSeconds.GetEnumerator()) {
                $limit = $factor * $cell.BaselineSeconds
                New-E2eCheck "i$($inst.Index) battle $($p.Key) wall time" (Format-Inv '{0:0.0} s' $p.Value) (Format-Inv '<= {0:0.0} s' $limit) ([double]$p.Value -le $limit)
            }
        }
    }
}

function Get-E2eRollbackChecks([E2eCell]$cell, [E2eInstance[]]$instances) {
    $seats = @($instances | ForEach-Object Seat)
    foreach ($inst in $instances) {
        $needRollbacks = $false
        $covered = $true        # every battle that needs rollbacks had its measured ping within its delay (GGPO's auto delay)
        $pings = @()
        $rollbacks = 0
        foreach ($battle in $inst.Battles.Values) {
            $tag = "i$($inst.Index) battle $($battle.Number)"
            if ($battle.Over -and -not $battle.Started) { New-E2eCheck "$tag start line" 'missing' 'present' $false }
            # An online battle runs on GGPO or not at all (no fallback to the game's own netcode): any other netcode fails,
            # and so does a cancelled battle in a run that expects its battles to be played.
            if ($battle.Started -and $battle.Netcode -ne 'ggpo') { New-E2eCheck "$tag netcode" $battle.Netcode 'ggpo' $false }
            if ($battle.Cancelled) { New-E2eCheck "$tag cancelled" $battle.Cancelled 'played on GGPO' $false }
            foreach ($why in $battle.PlanInvalid) { New-E2eCheck "$tag battle plan" "invalid: $why" 'valid' $false }
            if ($battle.PlanMissing) { New-E2eCheck "$tag battle plan members" "$($battle.PlanMissing) missing" 'all' $false 'info' }
            if ($battle.Over -and -not $battle.Summary) { New-E2eCheck "$tag summary" 'missing' 'present' $false; continue }
            if (-not $battle.Summary) { continue }
            $s = $battle.Summary
            New-E2eCheck "$tag refused rollbacks" $s.Refused 0 ($s.Refused -eq 0)
            if ($s.SlowestMs -gt $script:SlowFrameMs) { New-E2eCheck "$tag slowest frame" (Format-Inv '{0:0.0} ms' $s.SlowestMs) "<= $($script:SlowFrameMs) ms" $false 'info' }
            if ($battle.Netcode -ne 'ggpo') { continue }
            $others = @($seats | Where-Object { $_ -ne $inst.Seat })
            $f = Get-E2eLinkFrames $cell $inst $others
            $d = [math]::Max(0, $battle.Delay)
            $bound = [math]::Min($script:MaxRollbackDepth, [math]::Max(0, $f.L + $f.J - $d) + 2 + $f.LossBump)
            New-E2eCheck "$tag rollback depth" $s.Deepest "<= $bound (L $($f.L) J $($f.J) d $d)" ($s.Deepest -le $bound)
            $in = Get-E2eLinkFrames $cell $inst $others -Inbound
            # A spectator plays the host's confirmed frames only (GGPO spectator backend): it never rolls back.
            if ($in.L + $in.J -gt $d -and -not $inst.Spectates($battle)) {
                $needRollbacks = $true
                # The input delay covers a link whose measured one-way time (half the round trip) fits in d frames:
                # GGPO then has every input before it is needed, and 0 rollbacks is right (the model's L + J is the
                # impairment's worst case, not what the link measured).
                $oneWay = if ($battle.PingMs -gt 0) { [int][math]::Ceiling($battle.PingMs / 2 / $script:FrameMs) } else { -1 }
                if ($oneWay -lt 0 -or $oneWay -gt $d) { $covered = $false }
                $pings += "ping $($battle.PingMs) ms d $d"
            }
            $rollbacks += $s.Rollbacks

            $heldExpected = $cell.ExpectHeld -or ($f.L + $f.J -gt $d + $script:HeldSlackFrames)
            $counted = [math]::Max(0, $battle.Frames - $script:HeldGraceFrames)
            $heldLimit = [math]::Floor($script:HeldShare * $counted)
            if ($heldExpected) { New-E2eCheck "$tag held frames" $s.Held 'any (expect held)' $true 'info' }
            else { New-E2eCheck "$tag held frames" $s.Held "<= $heldLimit" ($s.Held -le $heldLimit) }

            if ($battle.Over -and -not $inst.Spectates($battle)) {
                # Sums are taken in the Fight scene only (Sidecar.cxx: InFight), so the frames to cover are its
                # 10th frames, from the scene lines; without them (an older sidecar) every 10th frame of the battle.
                $want = $battle.SumFramesWanted($battle.Frames)
                $basis = 'Fight frames/10'
                if ($want -lt 0) { $want = [math]::Floor($battle.Frames / $script:SumEvery); $basis = 'frames/10, no scene lines' }
                $have = @($battle.Finals.Keys | Where-Object { $_ -le $battle.Frames }).Count
                $limit = Format-Inv '>= {0:0} %' (100 * $script:FinalsCoverage)
                if ($want -gt 0) {
                    $share = $have / $want
                    New-E2eCheck "$tag finals coverage" (Format-Inv '{0:0.0} % ({1} of {2} {3})' (100 * $share) $have $want $basis) $limit ($share -ge $script:FinalsCoverage)
                } elseif ($cell.DropInstance -ge 0 -or $battle.Disconnects -gt 0) {
                    # A drop ends a battle early (OnlineBattle Close logs "over" even when the GGPO session never
                    # opened or Fight never came): nothing to cover is the drop's doing, which the drop checks judge.
                    New-E2eCheck "$tag finals coverage" "no $basis ($have finals), battle cut by a drop" $limit $false 'info'
                } else {
                    # No frame to cover is a battle the desync check never saw, not one it passed.
                    New-E2eCheck "$tag finals coverage" "no $basis ($have finals)" $limit $false
                }
            }
        }
        if ($needRollbacks) {
            if ($covered -and $rollbacks -eq 0) {
                New-E2eCheck "i$($inst.Index) rollbacks exercised" $rollbacks "> 0 (inbound L + J > d; measured $($pings -join ', '): the delay covers it)" $false 'info'
            } else {
                New-E2eCheck "i$($inst.Index) rollbacks exercised" $rollbacks '> 0 (inbound L + J > d)' ($rollbacks -gt 0) 'validity'
            }
        }
        # D21: the sidecar does not see the VDP records and its summary's ch3_inputs stays -1 (BUILD_PLAN SC2, I10),
        # so xlive's count is the only one judged.
        if (@($inst.Battles.Values | Where-Object { $_.Started })) { Get-E2eXliveCh3Check $inst }
    }
}

# D21 from xlive.log: no ch3 kind-1 record sent during a GGPO battle. xlive counts them over the whole process and
# logs the count every 10 s, so the count is the run's: every online battle is on GGPO, so any record is one too many.
# Records sent after the last traffic line (up to 10 s) are not in it.
function Get-E2eXliveCh3Check([E2eInstance]$inst) {
    $name = "i$($inst.Index) ch3 inputs (xlive)"
    if (-not $inst.TrafficLines) {
        return New-E2eCheck $name 'no xlive traffic line' '0 (D21)' $false 'validity'
    }
    New-E2eCheck $name "$($inst.Ch3Inputs) over the run ($($inst.TrafficLines) traffic lines)" '0 (D21)' ($inst.Ch3Inputs -eq 0)
}

function Get-E2eHealthChecks([E2eCell]$cell, [E2eInstance[]]$instances) {
    foreach ($inst in $instances) {
        $tag = "i$($inst.Index)"
        $problems = @()
        if ($inst.Dumps) { $problems += "$($inst.Dumps.Count) dump(s): $($inst.Dumps -join ', ')" }
        if ($inst.ExitedEarly -and -not $inst.Dropped) { $problems += "exited early $($inst.ExitDetail)".Trim() }
        New-E2eCheck "$tag process health" ($(if ($problems) { $problems -join '; ' } else { 'ok' })) 'no crash, no early exit' (-not $problems)

        $disconnects = $inst.Outside.Disconnects + (@($inst.Battles.Values | ForEach-Object Disconnects) | Measure-Object -Sum).Sum
        if ($cell.DropInstance -lt 0) {
            New-E2eCheck "$tag disconnects" $disconnects 0 ($disconnects -eq 0)
        } elseif ($cell.DropLobby -and -not $inst.Dropped) {
            # The members left behind must get back to the lobby: their host modifies the session again.
            $after = @($inst.ModifyLines | Where-Object { $_ -ge $inst.DropXliveMark }).Count
            New-E2eCheck "$tag back to the lobby after the drop" "$after XSessionModify after line $($inst.DropXliveMark)" '>= 1' ($inst.DropXliveMark -ge 0 -and $after -ge 1)
        }
    }
}

function Get-E2eBridgeChecks([E2eCell]$cell, [E2eBridgeStats[]]$stats, [int]$members) {
    $impairing = @($cell.Rules | Where-Object { $_.Impairs() })
    if (-not $impairing) { return }
    if (-not $stats) { New-E2eCheck 'bridge stats' 'no STATS line' 'present (impaired run)' $false; return }
    # I7 applies a rule at its origin bridge, so each bridge's STATS answer only for the rules of its own origin (the
    # hub for '*'): in asym-150 seat 0 delays everything, the others only their traffic to seat 0.
    foreach ($origin in @($impairing | ForEach-Object Origin | Sort-Object -Unique)) {
        $rules = @($impairing | Where-Object Origin -EQ $origin)
        $mine = @($stats | Where-Object Origin -EQ $origin)
        if (-not $mine) {
            $name = if ($origin -eq '*') { 'bridge stats' } else { "seat $origin bridge stats" }
            New-E2eCheck $name 'no STATS line' 'present (impaired run)' $false
            continue
        }
        # A tolerance needs one model: every rule of this origin the same, no outage or drop_every on top of the loss,
        # and over every link of the bridge (one STATS line counts them all; a rule for one seat covers them all only
        # with two members).
        $models = @($rules | ForEach-Object { "$($_.Target)/$($_.DelayMs)/$($_.JitterMs)/$($_.LossPct)/$($_.DropEvery)/$($_.Outage)/$($_.Class)" } | Sort-Object -Unique)
        $r = $rules[0]
        foreach ($s in $mine) {
            if ($models.Count -ne 1 -or $r.DropEvery -or $r.Outage -or $r.Class -ne 'all') {
                New-E2eCheck "$($s.Source) stats" "sent $($s.Sent) dropped $($s.Dropped)" 'present (mixed rules: no band)' ($s.Sent -gt 0) 'info'
                continue
            }
            # A rule for one seat covers a bridge's every link only with two members; the hub's STATS ('*') always count
            # the traffic to the other seats too (hub-1way-100: what goes to seat 0 is not delayed).
            if ($r.Target -ne '*' -and ($members -gt 2 -or $origin -eq '*')) {
                New-E2eCheck "$($s.Source) stats" "sent $($s.Sent) dropped $($s.Dropped)" "present (a rule to seat $($r.Target) of $members members: no band)" ($s.Sent -gt 0) 'info'
                continue
            }
            # The jitter draw is uniform over 0..jitter ms, so the delivered mean is delay + jitter/2.
            $wantDelay = $r.DelayMs + $r.JitterMs / 2
            $band = [math]::Max($script:StatsTolerance * $wantDelay, $script:StatsDelayFloorMs)
            New-E2eCheck "$($s.Source) delay" (Format-Inv '{0:0.0} ms' $s.DelayedMsMean) (Format-Inv '{0:0.0} +- {1:0.0} ms' $wantDelay $band) ([math]::Abs($s.DelayedMsMean - $wantDelay) -le $band)
            if ($r.LossPct -gt 0 -and $s.Sent -gt 0) {
                $p = $r.LossPct / 100
                # 10 % of the loss, or 3 standard deviations of a binomial over the packets sent when that is wider.
                $tol = [math]::Max($script:StatsTolerance * $p, 3 * [math]::Sqrt($p * (1 - $p) / $s.Sent))
                $got = $s.Dropped / $s.Sent
                New-E2eCheck "$($s.Source) loss" (Format-Inv '{0:0.00} %' (100 * $got)) (Format-Inv '{0:0.00} +- {1:0.00} %' (100 * $p) (100 * $tol)) ([math]::Abs($got - $p) -le $tol)
            }
        }
    }
}

function Get-E2eVerdict {
    <#
    Applies TEST_PLAN §4.3 to the parsed instances of one cell. Returns
    @{ status = pass|fail|invalid; passed; checks = E2eCheck[] }.
    #>
    param(
        [Parameter(Mandatory)][E2eCell]$Cell,
        [Parameter(Mandatory)][E2eInstance[]]$Instances,
        [E2eBridgeStats[]]$BridgeStats = @()
    )
    $checks = @(
        Get-E2eDesyncChecks $Cell $Instances
        Get-E2eCompletionChecks $Cell $Instances
        Get-E2eRollbackChecks $Cell $Instances
        Get-E2eHealthChecks $Cell $Instances
        Get-E2eBridgeChecks $Cell $BridgeStats $Instances.Count
    )
    $status = if (@($checks | Where-Object { $_.Kind -eq 'gate' -and -not $_.Ok })) { 'fail' }
    elseif (@($checks | Where-Object { $_.Kind -eq 'validity' -and -not $_.Ok })) { 'invalid' }
    else { 'pass' }
    @{ status = $status; passed = $status -eq 'pass'; checks = [E2eCheck[]]$checks }
}

# --- a run folder ------------------------------------------------------------------------------------------------

function Read-E2eLines([string]$path) {
    if (Test-Path -LiteralPath $path) { , [string[]]@(Get-Content -LiteralPath $path) } else { , [string[]]@() }
}

function ConvertTo-E2eCell([hashtable]$plan) {
    $rules = [System.Collections.Generic.List[E2eLinkRule]]::new()
    foreach ($r in @($plan['impair'])) { if ($r) { $rules.AddRange([E2eLinkRule[]](ConvertFrom-E2eImpair $r.config $r.origin)) } }
    [E2eCell]@{
        Scenario = $plan.scenario; Name = $plan.cell; Battles = $plan.battles; ExpectHeld = [bool]$plan['expectHeld']
        DropInstance = if ($null -ne $plan['drop']) { $plan.drop.instance } else { -1 }
        DropBattle = if ($null -ne $plan['drop']) { $plan.drop.battle } else { 0 }
        DropLobby = $null -ne $plan['drop'] -and [bool]$plan.drop['lobby']
        Rules = $rules.ToArray()
        BaselineSeconds = if ($plan['baselineSeconds']) { $plan.baselineSeconds } else { 0 }
    }
}

function Read-E2eRun {
    <#
    Reads a run folder (Invoke-E2e.ps1): plan.json, results.json when the run got that far, and each instance's
    data\sfxt.log, data\xlive.log and data\bridge.log, plus hub.log. Returns @{ cell; instances; bridgeStats }.
    #>
    param([Parameter(Mandatory)][string]$Run)
    $plan = Get-Content -LiteralPath (Join-Path $Run 'plan.json') -Raw | ConvertFrom-Json -AsHashtable
    $resultsPath = Join-Path $Run 'results.json'
    $results = if (Test-Path -LiteralPath $resultsPath) { Get-Content -LiteralPath $resultsPath -Raw | ConvertFrom-Json -AsHashtable } else { $null }
    $stats = [System.Collections.Generic.List[E2eBridgeStats]]::new()
    $hub = ConvertFrom-E2eBridgeLog (Read-E2eLines (Join-Path $Run 'hub.log')) 'hub'
    if ($hub) { $stats.Add($hub) }
    $instances = foreach ($p in $plan.instances) {
        $data = Join-Path $Run "i$($p.index)\data"
        $inst = ConvertFrom-E2eSidecarLog -Index $p.index -Lines (Read-E2eLines "$data\sfxt.log") -Seat $(if ($null -ne $p['seat']) { $p.seat } else { -1 })
        Add-E2eXliveLog $inst (Read-E2eLines "$data\xlive.log")
        $bridge = ConvertFrom-E2eBridgeLog (Read-E2eLines "$data\bridge.log") "i$($p.index) bridge" "$($p.index)"
        if ($bridge) { $stats.Add($bridge) }
        $r = if ($results) { @($results.instances | Where-Object { $_.index -eq $p.index })[0] } else { $null }
        if ($r) {
            $inst.Dropped = [bool]$r['dropped']
            $inst.DropXliveMark = if ($null -ne $r['dropXliveMark']) { $r.dropXliveMark } else { -1 }
            $inst.ExitedEarly = [bool]$r['exitedEarly']
            $inst.ExitDetail = [string]$r['exitDetail']
            $inst.Dumps = @($r['dumps'] | Where-Object { $_ })
            if ($r['battleSeconds']) { foreach ($k in $r.battleSeconds.Keys) { $inst.BattleSeconds[[int]$k] = [double]$r.battleSeconds[$k] } }
        }
        $inst
    }
    @{ cell = ConvertTo-E2eCell $plan; instances = [E2eInstance[]]@($instances); bridgeStats = $stats.ToArray() }
}

function Format-E2eVerdict {
    <# One line per check, for the console. #>
    param([Parameter(Mandatory)][hashtable]$Verdict)
    foreach ($c in $Verdict.checks) {
        $mark = if ($c.Ok) { 'ok  ' } elseif ($c.Kind -eq 'info') { 'note' } elseif ($c.Kind -eq 'validity') { 'INV ' } else { 'FAIL' }
        '{0} {1}: {2} (limit {3})' -f $mark, $c.Name, $c.Measured, $c.Limit
    }
    "verdict: $($Verdict.status)"
}

Export-ModuleMember -Function ConvertFrom-E2eImpair, ConvertFrom-E2eSidecarLog, Add-E2eXliveLog, ConvertFrom-E2eBridgeLog,
    Get-E2eVerdict, Read-E2eRun, ConvertTo-E2eCell, Format-E2eVerdict
