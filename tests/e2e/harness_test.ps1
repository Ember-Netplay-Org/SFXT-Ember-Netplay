#Requires -Version 7.2
# SfxtE2eHarness: the e2e harness without a game. The flow language (scripts/e2e/Flow.psm1) parsed and run on a fake
# world with a manual clock, and Invoke-E2e.ps1 -DryRun for two-hub and two-pc compared with
# tests/e2e/expected/<scenario>-dryrun.txt (BUILD_PLAN E2H "Pass", M1). -Update rewrites those files from the current
# harness. The flows M1 adds must parse.
using module ..\..\scripts\e2e\Flow.psm1
using module ..\..\scripts\e2e\E2e.psm1
using module ..\..\scripts\e2e\TestPc.psm1
using module ..\..\scripts\e2e\MatrixRun.psm1
param([switch]$Update)
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$failed = [System.Collections.Generic.List[string]]::new()

function Case([string]$Name, [scriptblock]$Body) {
    try { & $Body; Write-Host "ok   $Name" }
    catch { Write-Host "FAIL $Name`n     $($_.Exception.Message)`n     $($_.ScriptStackTrace -split "`n" | Select-Object -First 2)"; $failed.Add($Name) }
}
function Assert([bool]$Condition, [string]$Message) { if (-not $Condition) { throw $Message } }
function Assert-Throws([scriptblock]$Body, [string]$Like) {
    try { & $Body } catch { Assert ($_.Exception.Message -like $Like) "error '$($_.Exception.Message)', want like '$Like'"; return }
    throw "no error, want like '$Like'"
}

# A world for the flows: each instance's log lines appear at set times after its launch; the sidecar takes a press
# 250 ms after it is written, as Match.cxx's 15-frame poll would.
class FakeIo : E2eFlowIo {
    [long]$Now
    [hashtable]$Script = @{}          # instance -> @( @{ at; log; line } )
    [hashtable]$Delivered = @{}       # "i/n" -> $true
    [hashtable]$LaunchedAt = @{}
    [hashtable]$PressAt = @{}         # instance -> when the pending press was written
    [hashtable]$NeedVar = @{}         # instance -> a variable its env needs
    [hashtable]$DiesAt = @{}          # instance -> ms after launch
    [hashtable]$OnPress = @{}         # instance -> lines the press's own round trip brings (a remote mirror), logged before it
    [System.Collections.Generic.List[string]]$Events = [System.Collections.Generic.List[string]]::new()

    [string[]] ReadNewLines([int]$i, [string]$log) {
        $out = [System.Collections.Generic.List[string]]::new()
        $lines = @($this.Script[$i])
        for ($n = 0; $n -lt $lines.Count; $n++) {
            $l = $lines[$n]
            if ($l.log -ne $log -or $this.Delivered.ContainsKey("$i/$n") -or $this.Now - $this.LaunchedAt[$i] -lt $l.at) { continue }
            $this.Delivered["$i/$n"] = $true
            $out.Add($l.line)
        }
        return $out.ToArray()
    }
    [bool] PressPending([int]$i) {
        if ($this.PressAt.ContainsKey($i) -and $this.Now - $this.PressAt[$i] -ge 250) { $this.PressAt.Remove($i) }
        return $this.PressAt.ContainsKey($i)
    }
    [void] WritePress([int]$i, [string]$mask) {
        if ($this.PressAt.ContainsKey($i)) { throw "i$i press $mask written over a pending one" }
        $this.PressAt[$i] = $this.Now
        $this.Events.Add("i$i press $mask @$($this.Now)")
        if ($this.OnPress.ContainsKey($i)) { $this.Script[$i] = @($this.Script[$i]) + @($this.OnPress[$i]); $this.OnPress.Remove($i) }
    }
    [bool] Launch([int]$i, [hashtable]$vars) {
        if ($this.NeedVar.ContainsKey($i) -and -not $vars.ContainsKey($this.NeedVar[$i])) { return $false }
        $this.LaunchedAt[$i] = $this.Now
        $this.Events.Add("i$i launch @$($this.Now)")
        return $true
    }
    [bool] Alive([int]$i) { return -not ($this.DiesAt.ContainsKey($i) -and $this.Now - $this.LaunchedAt[$i] -ge $this.DiesAt[$i]) }
    [void] Kill([int]$i) { $this.Events.Add("i$i kill @$($this.Now)") }
    [string] Shot([int]$i, [string]$name) { $this.Events.Add("i$i shot $name"); return "i$i\shots\$name.png" }
    [long] NowMs() { return $this.Now }
    [void] Sleep([int]$ms) { $this.Now += $ms }
}

function Line([int]$At, [string]$Log, [string]$Text) { @{ at = $At; log = $Log; line = $Text } }

# The two-PC IO with the ssh replaced: each RunRemote takes the next scripted reply ($null: the call fails).
class FakeTwoPcIo : E2eTwoPcIo {
    [long]$Now
    [System.Collections.Generic.Queue[object]]$Replies = [System.Collections.Generic.Queue[object]]::new()
    [System.Collections.Generic.List[string]]$Scripts = [System.Collections.Generic.List[string]]::new()

    FakeTwoPcIo([string]$run, [System.Collections.IDictionary]$plan) : base($run, $plan, 'X:\game', 'direct') {}

    [string] RunRemote([E2eRemoteInstance]$r, [string]$script) {
        $this.Scripts.Add($script)
        if ($this.Replies.Count -eq 0) { throw 'no reply scripted' }
        $reply = $this.Replies.Dequeue()
        if ($null -eq $reply) { throw 'ssh: Connection reset by peer' }
        return $reply
    }
    [long] NowMs() { return $this.Now }
    [void] Report([string]$line) {}
}

# A state reply as the remote StateScript prints it: what xlive.log gained from byte From, press and alive.
function StateReply([long]$From, [string]$Xlive, [bool]$Press = $false, [bool]$Alive = $true) {
    $logs = @{}
    if ($Xlive) { $logs['xlive.log'] = @{ from = $From; b64 = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($Xlive)) } }
    @{ logs = $logs; press = $Press; alive = $Alive; game = 42 } | ConvertTo-Json -Depth 4 -Compress
}

# --- the language ------------------------------------------------------------------------------------------------

Case 'flow syntax: steps, quotes, comments, ";" and counts' {
    $steps = ConvertFrom-E2eFlow -Source 'host-two.flow' -Text @'
# host-two.flow
wait  sidecar  'sidecar: SFxT Ember'            60s
press 0x2 ; press 0x2 ; press 0x40              # main menu -> online
wait  xlive    'XSessionModify flags 0x0000002f' 30s
emit  ticket   sidecar 'online: room ticket (\S+)'
wait  xlive    'XSessionJoinRemote' x2          2m
expect sidecar 'it''s; # not a comment' 500ms
press 0x40 x3
shot  lobby-start
kill
'@
    Assert ($steps.Count -eq 11) "11 steps, got $($steps.Count)"
    Assert ($steps[0].Kind -eq 'Wait' -and $steps[0].Log -eq 'sidecar' -and $steps[0].TimeoutMs -eq 60000) 'wait'
    Assert ($steps[1].Mask -eq '0x2' -and $steps[3].Mask -eq '0x40' -and $steps[3].Source -eq 'host-two.flow:3') 'presses split on ;'
    Assert ($steps[5].Name -eq 'ticket' -and $steps[5].TimeoutMs -eq 60000) 'emit with the default timeout'
    Assert ($steps[6].Count -eq 2 -and $steps[6].TimeoutMs -eq 120000) 'x2 and 2m'
    Assert ($steps[7].Kind -eq 'Expect' -and $steps[7].Pattern -eq "it's; # not a comment" -and $steps[7].TimeoutMs -eq 500) 'quoted text keeps ; # and '''
    Assert ($steps[8].Count -eq 3 -and $steps[9].Kind -eq 'Shot' -and $steps[9].Name -and $steps[10].Kind -eq 'Kill' -eq 'lobby-start') 'press x3, shot'
}

Case 'flow syntax errors name the file and line' {
    Assert-Throws { ConvertFrom-E2eFlow -Source 'f.flow' -Text "press 0x40`nwait xlive 'XSessionStart'" } "f.flow:2: wait needs*"
    Assert-Throws { ConvertFrom-E2eFlow -Source 'f.flow' -Text "wait xlive 'XSessionStart' 30" } "f.flow:1: every wait needs a timeout*"
    Assert-Throws { ConvertFrom-E2eFlow -Text "wait game 'x' 30s" } "*unknown log 'game'*"
    Assert-Throws { ConvertFrom-E2eFlow -Text 'press 40' } "*not a hex mask*"
    Assert-Throws { ConvertFrom-E2eFlow -Text "wait xlive 'open 30s" } "*unterminated quote*"
    Assert-Throws { ConvertFrom-E2eFlow -Text "emit t sidecar 'no group' 5s" } "*needs a (group)*"
    Assert-Throws { ConvertFrom-E2eFlow -Text "wait xlive '(' 5s" } "*bad regex*"
    Assert-Throws { ConvertFrom-E2eFlow -Text 'jump 3' } "*unknown step 'jump'*"
    Assert-Throws { ConvertFrom-E2eFlow -Text "guard sidecar 'x' 30s" } "*guard needs <log> <regex>*"
    Assert-Throws { ConvertFrom-E2eFlow -Text "guard game 'x'" } "*unknown log 'game'*"
    Assert-Throws { ConvertFrom-E2eFlow -Text 'guard sidecar ''${t} x''' } "*takes no*"
    Assert-Throws { ConvertFrom-E2eFlow -Text 'stop-after 0' } "*stop-after needs a battle count*"
    Assert-Throws { ConvertFrom-E2eFlow -Text 'stop-after' } "*stop-after needs a battle count*"
}

Case 'guard and stop-after parse' {
    $steps = ConvertFrom-E2eFlow -Text "guard sidecar '^room: match \d+ over: (failed|abandoned)'`nstop-after 2"
    Assert ($steps[0].Kind -eq 'Guard' -and $steps[0].Log -eq 'sidecar' -and $steps[0].Pattern -eq '^room: match \d+ over: (failed|abandoned)') 'guard'
    Assert ($steps[1].Kind -eq 'StopAfter' -and $steps[1].Count -eq 2) 'stop-after'
}

Case 'a guard fails the run the moment its line comes, and sees lines logged before it was set' {
    $io = [FakeIo]::new()
    $io.Script[0] = @((Line 100 sidecar 'net: online battle 1 cancelled (no seat)'), (Line 5000 sidecar 'room: match 1 over: failed (winners 0), no battle came within 4 minutes'))
    $io.Script[1] = @((Line 100 sidecar 'lobby: in the Endless lobby as guest'))
    $a = ConvertFrom-E2eFlow -Source a -Text "guard sidecar '^room: match \d+ over: (failed|abandoned)'`nwait sidecar 'e2e: battle 1 start:' 8m"
    $b = ConvertFrom-E2eFlow -Source b -Text "wait sidecar 'e2e: battle 1 start:' 8m"
    $r = Invoke-E2eFlows -Flows @($a, $b) -Io $io
    Assert (-not $r.passed) 'failed'
    Assert ($r.failure -like "a:1: guard sidecar*-> the log has 'room: match 1 over: failed (winners 0), no battle came within 4 minutes' (while on a:2: wait sidecar*") "failure: $($r.failure)"
    Assert ($io.Now -ge 5000 -and $io.Now -lt 6000) "the run ended at $($io.Now) ms, not when the line came (5000 ms) or 8 min later"
    Assert ($io.Events -contains 'i0 shot fail-a_1') 'a picture, named after the guard'
    # A line from before the guard counts: the guard looks at the whole log.
    $io = [FakeIo]::new()
    $io.Script[0] = @((Line 100 sidecar 'net: online battle 1 cancelled (no seat)'), (Line 200 sidecar 'lobby: in the Endless lobby as host'))
    $r = Invoke-E2eFlows -Flows @(, (ConvertFrom-E2eFlow -Text "wait sidecar 'lobby: in the' 5s`nguard sidecar '^net: online battle \d+ cancelled'`nwait sidecar 'never' 8m")) -Io $io
    Assert (-not $r.passed -and $r.failure -like "*guard*cancelled (no seat)*" -and $io.Now -lt 2000) "an earlier line: $($r.failure) at $($io.Now)"
    # No guard line: the flow runs as it would without the guard.
    $io = [FakeIo]::new()
    $io.Script[0] = @((Line 100 sidecar 'room: match 1 over: side1 (winners 1)'), (Line 300 sidecar 'e2e: battle 2 start: x'))
    $r = Invoke-E2eFlows -Flows @(, (ConvertFrom-E2eFlow -Text "guard sidecar '^room: match \d+ over: (failed|abandoned)'`nwait sidecar 'e2e: battle 2 start:' 5s")) -Io $io
    Assert $r.passed "failed: $($r.failure)"
}

Case 'stop-after: a run of n battles ends its flow at stop-after n; a full run keeps every step; none to stop at throws' {
    $steps = ConvertFrom-E2eFlow -Source f -Text "wait sidecar 'battle 1 over' 8m`nstop-after 1`nwait sidecar 'battle 2 over' 8m`nstop-after 2`nwait sidecar 'battle 3 over' 8m"
    $one = Select-E2eFlowSteps -Steps $steps -Battles 1
    Assert ($one.Count -eq 1 -and $one[0].Pattern -eq 'battle 1 over') "1: $($one.Text -join ' | ')"
    $two = Select-E2eFlowSteps -Steps $steps -Battles 2
    Assert ($two.Count -eq 2 -and $two[1].Pattern -eq 'battle 2 over') "2: $($two.Text -join ' | ')"
    $all = Select-E2eFlowSteps -Steps $steps -Battles 3 -Full
    Assert ($all.Count -eq 3 -and -not @($all | Where-Object Kind -EQ 'StopAfter').Count) 'full: every step, no stop-after'
    Assert-Throws { Select-E2eFlowSteps -Steps $steps -Battles 4 -Source 'f.flow' } "*f.flow have no 'stop-after 4'*"
    # Left in a run's steps it does nothing.
    $io = [FakeIo]::new(); $io.Script[0] = @()
    Assert (Invoke-E2eFlows -Flows @(, (ConvertFrom-E2eFlow -Text 'stop-after 1')) -Io $io).passed 'a no-op'
}

Case 'plans: a cell plays one match unless the scenario keeps more (matchesByCell), and the room flows stop there' {
    $m = Read-E2eMatrix
    $flowDir = Join-Path $root 'scripts\e2e\flows'
    foreach ($t in @(@('testpc-2', 'clean', 1), @('testpc-2', 'hub-seats', 1), @('testpc-2', 'hub-1way-100', 1), @('testpc-3', 'clean', 2), @('testpc-3', 'hub-seats', 1),
            @('testpc-4', 'clean', 3), @('testpc-4', 'hub-seats', 1), @('testpc-4-2v2', 'clean', 1), @('testpc-4-2v2', 'hub-seats', 1), @('testpc-3-challenger', 'clean', 3),
            @('m3-2pc-imp', 'loss-2', 1), @('two-pc', 'clean', 2))) {
        $p = Resolve-E2ePlan -Matrix $m -Scenario $t[0] -Cell $t[1] -OutDir 'X:\e2e' -Stamp 's'
        Assert ($p.battles -eq $t[2]) "$($t[0])/$($t[1]): $($p.battles) battles, want $($t[2])"
        $flows = Get-E2eFlows -Matrix $m -Plan $p -FlowDir $flowDir
        $waits = @($flows[0] | Where-Object { $_.Kind -eq 'Wait' -and $_.Pattern -match '^e2e: battle (\d+) summary' } | ForEach-Object { [int]([regex]::Match($_.Pattern, 'battle (\d+)').Groups[1].Value) })
        if ($t[0] -like 'testpc-*') { Assert (($waits -join ',') -eq ((1..$t[2]) -join ',')) "$($t[0])/$($t[1]) waits for battles $($waits -join ',')" }
        $guards = @($flows[0] | Where-Object Kind -EQ 'Guard')
        Assert ($guards.Count -eq 2) "$($t[0])/$($t[1]): $($guards.Count) guards from matrix.json preflight"
    }
    # One round of at most 30 s per match on every instance (E2E-QUICK, matrix.json env).
    $p = Resolve-E2ePlan -Matrix $m -Scenario 'testpc-2' -Cell 'clean' -OutDir 'X:\e2e' -Stamp 's'
    Assert ($p.instances[1].env.SFXT_TEST_ROUNDS -eq '1' -and $p.instances[1].env.SFXT_TEST_TIMER -eq '30') 'the test rules in every instance env'
    # A cell with no matches plays one; a scenario's matchesByCell keeps its rotation.
    $m.cells['clean'].Remove('matches')
    Assert ((Resolve-E2ePlan -Matrix $m -Scenario 'testpc-2' -Cell 'clean' -OutDir 'X:\e2e' -Stamp 's').battles -eq 1) 'no matches: 1'
    Assert ((Resolve-E2ePlan -Matrix $m -Scenario 'testpc-4' -Cell 'clean' -OutDir 'X:\e2e' -Stamp 's').battles -eq 3) 'matchesByCell: 3'
    $m.cells['hub-seats'].matches = 0
    Assert-Throws { Resolve-E2ePlan -Matrix $m -Scenario 'testpc-2' -Cell 'hub-seats' -OutDir 'X:\e2e' -Stamp 's' } '*matches must be 1 or more*'
}

Case 'plans: -Group b puts a two-game run on the test PC''s slots 2 and 3, with their own ports, hub, tiles, tasks and lock' {
    $m = Read-E2eMatrix
    $p = Resolve-E2ePlan -Matrix $m -Scenario 'testpc-2' -Cell 'hub-seats' -OutDir 'X:\e2e' -Stamp 's' -Group 'b'
    $i = @($p.instances)
    Assert ($p.group -eq 'b' -and $i[0].remote.slot -eq 2 -and $i[1].remote.slot -eq 3) 'slots 2, 3'
    Assert ($i[0].portBase -eq 17200 -and $i[1].env.SFXT_BRIDGE_PORT -eq '17300') 'B = 17000 + 100 * slot'
    Assert ($i[0].env.SFXT_SEAT -eq '0' -and $i[1].env.SFXT_INSTANCE -eq '1' -and $i[1].env.SFXT_NAME -eq 'E2E-1') 'seat, identity and name stay the room''s'
    Assert ($i[1].env.SFXT_LINK_PORT -eq '16910' -and ($p.hub.args -join ' ') -like 'hub --link 16910 --impair*' -and $p.hub.link -eq 16910) 'group b''s hub link'
    Assert ($p.hub.remote.task -eq 'SfxtE2eHub-b' -and $p.hub.remote.exe -eq 'E:\GAMES\sfxt-bin\e2e\bin\i2\sfxt-bridge.exe') 'its hub task, from its first slot''s package'
    Assert ($i[0].remote.bin -eq 'E:\GAMES\sfxt-bin\e2e\bin\i2' -and $i[1].remote.gameDir -eq 'E:\GAMES\sfxt-bin\inst3') 'its package folders and game copies'
    Assert (($i[0].remote.tile -join ',') -eq '0,720,1280,720' -and ($i[1].remote.tile -join ',') -eq '1280,720,1280,720') 'its row of tiles'
    Assert ($i[0].remote.data -eq 'E:\GAMES\sfxt-bin\e2e\s-testpc-2-hub-seats\i0\data') 'its data in its own run folder'
    Assert (@($p.locks).Count -eq 1 -and $p.locks[0].lock -eq 'D:\sfxt-re\tmp\testpc-b.lock' -and $p.locks[0].machineLock -eq 'D:\sfxt-re\tmp\testpc.lock' -and $i[0].remote.lock -eq $p.locks[0].lock) 'its lock'
    $a = Resolve-E2ePlan -Matrix $m -Scenario 'testpc-2' -OutDir 'X:\e2e' -Stamp 's' -Group 'a'
    Assert ($a.instances[1].portBase -eq 17100 -and $a.instances[1].env.SFXT_LINK_PORT -eq '16900' -and $a.hub.remote.task -eq 'SfxtE2eHub-a') 'group a: slots 0 and 1, as a whole-machine run'
    # One game in a group still takes its copy (the other group's game is not in the source install's folder).
    $l = Resolve-E2ePlan -Matrix $m -Scenario 'lobby-pc' -OutDir 'X:\e2e' -Stamp 's' -Group 'b'
    Assert ($l.instances[0].remote.gameDir -eq 'E:\GAMES\sfxt-bin\inst2' -and $l.instances[0].env.SFXT_BRIDGE_PORT -eq '17200') 'lobby-pc in group b'
    # The whole machine: as before groups, plus every group's lock after the machine's.
    $w = Resolve-E2ePlan -Matrix $m -Scenario 'testpc-4' -OutDir 'X:\e2e' -Stamp 's'
    Assert (-not $w.group -and $w.hub.remote.task -eq 'SfxtE2eHub' -and $w.instances[3].remote.slot -eq 3 -and $w.instances[3].env.SFXT_LINK_PORT -eq '16900') 'whole machine'
    Assert (((@($w.locks[0].lock) + @($w.locks[0].groups)) -join ',') -eq 'D:\sfxt-re\tmp\testpc.lock,D:\sfxt-re\tmp\testpc-a.lock,D:\sfxt-re\tmp\testpc-b.lock') "locks: $($w.locks | ConvertTo-Json -Compress)"
    Assert-Throws { Resolve-E2ePlan -Matrix $m -Scenario 'testpc-3' -OutDir 'X:\e2e' -Stamp 's' -Group 'a' } "*3 games, and group 'a' has 2 slots*"
    Assert-Throws { Resolve-E2ePlan -Matrix $m -Scenario 'two-pc' -OutDir 'X:\e2e' -Stamp 's' -Group 'a' } '*-Group needs every game on one other machine*'
    Assert-Throws { Resolve-E2ePlan -Matrix $m -Scenario 'testpc-2' -OutDir 'X:\e2e' -Stamp 's' -Group 'c' } "*no instance group 'c'*"
}

Case 'group b''s remote names: its tasks, shot agent, bridge stop and preflight are its slots''' {
    $tmp = Join-Path ([IO.Path]::GetTempPath()) "sfxt-groupb-$PID"
    try {
        $m = Read-E2eMatrix
        $p = Resolve-E2ePlan -Matrix $m -Scenario 'testpc-2' -Cell 'hub-seats' -OutDir $tmp -Stamp 's' -Group 'b'
        foreach ($i in 0, 1) { New-Item -ItemType Directory -Force (Join-Path $p.run "i$i\data"), (Join-Path $p.run "i$i\bin") | Out-Null }
        $io = [FakeTwoPcIo]::new($p.run, $p)
        Assert ($io.Remote[1].Slot -eq 3 -and $io.HubTask() -eq 'SfxtE2eHub-b') 'slot and hub task'
        $io.Replies.Enqueue("shot agent up`npid 77")
        Assert ($io.Launch(1, @{})) 'launched'
        Assert ($io.Scripts[0] -like "*-TaskName 'SfxtE2eShot3'*-TaskName 'SfxtE2e3'*E:\GAMES\sfxt-bin\e2e\bin\i3\sfxt-ember-launcher.exe*") 'its tasks, its package'
        Assert ($io.Scripts[0] -notlike "*'SfxtE2e1'*") 'not instance 1''s task'
        $pre = Get-E2ePreflightScript -Matrix $m -Plan $p -Instance $p.instances[1]
        [void][scriptblock]::Create($pre)
        Assert ($pre -like "*ExecutablePath -EQ `$exe*" -and $pre -like "*E:\GAMES\sfxt-bin\inst3\SFTK.exe*" -and $pre -like "*17300, 17301*" -and $pre -like "*'I1 '*") 'a group minds only an SFTK from its own copy; its ports; tagged'
        $pre0 = Get-E2ePreflightScript -Matrix $m -Plan $p -Instance $p.instances[0] -First
        Assert ($pre0 -like '*16910*' -and $pre0 -like '*"steam "*') 'the first game checks the hub link and Steam'
        $whole = Resolve-E2ePlan -Matrix $m -Scenario 'testpc-2' -OutDir $tmp -Stamp 's2'
        Assert ((Get-E2ePreflightScript -Matrix $m -Plan $whole -Instance $whole.instances[0]) -like '*Get-Process SFTK*') 'the whole machine minds any SFTK'
    } finally {
        Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
    }
}

Case 'the one-tar publish and the one-call end: scripts that parse and do what the per-game path did' {
    $tmp = Join-Path ([IO.Path]::GetTempPath()) "sfxt-onecall-$PID"
    try {
        $p = Resolve-E2ePlan -Matrix (Read-E2eMatrix) -Scenario 'testpc-2' -Cell 'hub-seats' -OutDir $tmp -Stamp 's' -Group 'b'
        $pub = Get-E2ePublishScript -Tar 'E:\GAMES\sfxt-bin\e2e\s\publish-1.tar' -Instances @($p.instances)
        [void][scriptblock]::Create($pub)
        foreach ($want in "*tar.exe -xf*", "*Where-Object Path -like 'E:\GAMES\sfxt-bin\e2e\bin\i2\*'*Stop-Process*", "*`$bin = 'E:\GAMES\sfxt-bin\e2e\bin\i3'*Remove-Item -Recurse*",
            "*'E:\GAMES\sfxt-bin\e2e\s-testpc-2-hub-seats\i1\tools'*", "*Join-Path 'E:\GAMES\sfxt-bin\e2e\s-testpc-2-hub-seats\i1\data' 'documents'*", "*'publish ok'*") {
            Assert ($pub -like $want) "publish script lacks $want"
        }
        foreach ($i in 0, 1) { New-Item -ItemType Directory -Force (Join-Path $p.run "i$i\data") | Out-Null }
        $io = [FakeTwoPcIo]::new($p.run, $p)
        $io.Remote[0].GamePid = 41; $io.Remote[0].LauncherPid = 31; $io.Remote[1].GamePid = 42; $io.Remote[1].LauncherPid = 32
        $end = Get-E2eEndScript -Io $io -Remotes @($io.Remote[0], $io.Remote[1]) -Tar 'E:\x.tar' -Hub
        [void][scriptblock]::Create($end)
        $order = 'Stop-Process -Id 41,31,42,32', "'stop'", 'hub.log', "'SfxtE2e2', 'SfxtE2eShot2', 'SfxtE2eStop2', 'SfxtE2e3', 'SfxtE2eShot3', 'SfxtE2eStop3', 'SfxtE2eHub-b'", 'CrashDumps', "'tools'", 'tar.exe -cf'
        $at = @($order | ForEach-Object { $end.IndexOf($_) })
        Assert (-not ($at -contains -1)) "end script lacks one of: $(($order | Where-Object { $end.IndexOf($_) -lt 0 }) -join ' | ')"
        Assert ((($at | Sort-Object) -join ',') -eq ($at -join ',')) "the games close, the agents and the hub stop, the tasks go, then the dumps and the tar: $($at -join ',')"
        Assert ($end -like "*'dump I1 '*" -and $end -like "*'*.42.dmp'*") 'dumps per instance by its pids'
        Assert ((Get-E2eEndScript -Io $io -Remotes @($io.Remote[0]) -Tar 'E:\x.tar') -notlike '*hub.log*') 'no hub part without -Hub'
    } finally {
        Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
    }
}

Case 'locks: a whole-machine run takes the machine lock (marked) and every group lock; a group run waits on an unmarked machine lock only' {
    $dir = Join-Path ([IO.Path]::GetTempPath()) "sfxt-locks-$PID"
    New-Item -ItemType Directory -Force $dir | Out-Null
    $pcLock = Join-Path $dir 'pc.lock'; $aLock = Join-Path $dir 'a.lock'; $bLock = Join-Path $dir 'b.lock'
    try {
        $held = [System.Collections.Generic.List[string]]::new()
        Enter-E2eMachineLocks -Plan @{ locks = @(@{ machine = 'testpc'; lock = $pcLock; groups = @($aLock, $bLock) }) } -Owner 'whole' -Held $held
        Assert (($held -join ',') -eq "$pcLock,$aLock,$bLock") "held: $($held -join ', ')"
        Assert ((Get-Content $pcLock -Raw) -match '(?m)^groups: ') 'the machine lock says its holder takes the group locks'
        foreach ($l in $held) { Exit-E2eLock $l }
        # A machine lock with no groups: line (an older harness, a person): the group run gives its lock back and waits.
        Set-Content $pcLock 'Invoke-E2e testpc-3 old 2026-11-10'
        $held = [System.Collections.Generic.List[string]]::new()
        $groupPlan = @{ locks = @(@{ machine = 'testpc'; group = 'b'; lock = $bLock; machineLock = $pcLock }) }
        Assert-Throws { Enter-E2eMachineLocks -Plan $groupPlan -Owner 'g' -Held $held -RetrySeconds 0 -MaxMinutes 0 } '*pc.lock is still held*'
        Assert (-not (Test-Path $bLock) -and -not $held.Count) 'the group lock was given back'
        # A marked machine lock (a whole-machine run waiting for this group): the group run goes on.
        Set-Content $pcLock "whole 2026-11-10`ngroups: this run takes every instance group lock too"
        Enter-E2eMachineLocks -Plan $groupPlan -Owner 'g' -Held $held
        Assert (($held -join ',') -eq $bLock -and (Get-Content $bLock -Raw) -like 'g (group b) *') 'held under a marked machine lock'
        Exit-E2eLock $bLock
        Remove-Item $pcLock
        $held.Clear()
        Enter-E2eMachineLocks -Plan $groupPlan -Owner 'g' -Held $held
        Assert ($held.Count -eq 1) 'no machine lock: held'
    } finally {
        Remove-Item -Recurse -Force $dir -ErrorAction SilentlyContinue
    }
}

Case 'matrix: two-game runs pack two at a time, 3-4 game runs alone, back to back' {
    $m = Read-E2eMatrix
    $jobs = @(New-E2eMatrixJobs -Matrix $m -Runs 'testpc-2/clean', 'testpc-4/hub-seats', 'testpc-2/hub-seats', 'two-pc', 'testpc-2/hub-1way-100', 'lobby-pc' -OverheadMinutes 2 -MatchMinutes 4)
    Assert ((($jobs | ForEach-Object Kind) -join ',') -eq 'group,whole,group,whole,group,group') "kinds: $(($jobs | ForEach-Object Kind) -join ',')"
    Assert ($jobs[0].EstimateMinutes -eq 6 -and $jobs[3].EstimateMinutes -eq 10 -and $jobs[5].EstimateMinutes -eq 2) 'estimates: 2 + 4 per match (two-pc keeps 2)'
    $s = Get-E2eMatrixSchedule -Jobs $jobs
    $line = @($s | ForEach-Object { '{0}@{1}{2}' -f $_.Job.Number, $_.Start, $(if ($_.Group) { $_.Group } else { '' }) }) -join ' '
    # 1 (a) and 3 (b) at 0, both end at 6; 5 takes a, 6 takes b; 5 ends at 12 (6 at 8); then 2 and 4 alone.
    Assert ($line -eq '1@0a 3@0b 5@6a 6@6b 2@12 4@18') "schedule: $line"
    foreach ($e in $s) {
        $beside = @($s | Where-Object { $_ -ne $e -and $_.Start -lt $e.End -and $e.Start -lt $_.End })
        if (-not $e.Group) { Assert (-not $beside.Count) "$($e.Job.Label()) shares the machine" }
        else { Assert (-not @($beside | Where-Object { -not $_.Group -or $_.Group -eq $e.Group }).Count) "$($e.Job.Label()) shares its group" }
    }
    Assert ($null -eq (Select-E2eMatrixNext -Queue $jobs -Running @(@{ Job = $jobs[1]; Group = '' }))) 'nothing beside a whole-machine run'
    Assert ((Select-E2eMatrixNext -Queue @($jobs[1], $jobs[2]) -Running @(@{ Job = $jobs[0]; Group = 'a' })).Group -eq 'b') 'a group job passes a whole one while a group runs'
    Assert ($null -eq (Select-E2eMatrixNext -Queue @($jobs[1]) -Running @(@{ Job = $jobs[0]; Group = 'a' }))) 'a whole job waits for the machine'
    Assert-Throws { New-E2eMatrixJobs -Matrix $m -Runs 'testpc-2/50-10-1' } "*does not run cell*"
}

Case 'Invoke-E2eMatrix.ps1 runs the jobs as packed, again after a failure, and ends with the table' {
    $out = Join-Path ([IO.Path]::GetTempPath()) "sfxt-matrix-$PID"
    $pkg = Join-Path $out 'package'
    New-Item -ItemType Directory -Force $pkg | Out-Null
    try {
        # -Command, not -File: -ExtraEnv is a hashtable.
        $q = { param($s) "'" + $s.Replace("'", "''") + "'" }
        $console = & pwsh -NoProfile -Command ("& $(& $q (Join-Path $root 'scripts\e2e\Invoke-E2eMatrix.ps1')) -Runs 'testpc-2/clean', 'testpc-2/hub-seats', 'testpc-3/clean', 'testpc-2/hub-1way-100' " +
            "-OutDir $(& $q $out) -Package $(& $q $pkg) -PollSeconds 1 -ExtraEnv @{ SFXT_X = 'y' } -Invoke $(& $q (Join-Path $PSScriptRoot 'fake_invoke_e2e.ps1')); exit `$LASTEXITCODE")
        Assert ($LASTEXITCODE -eq 0) "exit $LASTEXITCODE (every run passed on its last try)`n$($console -join "`n")"
        $runs = @(Get-ChildItem $out -Filter 'fake-*.json' | ForEach-Object { Get-Content $_.FullName -Raw | ConvertFrom-Json } | Sort-Object start)
        Assert ($runs.Count -eq 5) "$($runs.Count) runs, want 5 (one again)"
        $t2c = $runs | Where-Object { $_.cell -eq 'clean' -and $_.scenario -eq 'testpc-2' }
        $t2s = $runs | Where-Object { $_.cell -eq 'hub-seats' }
        $t3 = $runs | Where-Object { $_.scenario -eq 'testpc-3' }
        Assert ($t2c.group -and $t2s.group -and $t2c.group -ne $t2s.group -and $t2c.start -lt $t2s.end -and $t2s.start -lt $t2c.end) 'the two two-game runs side by side, one per group'
        Assert (-not $t3.group -and -not @($runs | Where-Object { $_ -ne $t3 -and $_.start -lt $t3.end -and $t3.start -lt $_.end }).Count) 'the three-game run alone, on the whole machine'
        Assert (@($runs | Where-Object { $_.cell -eq 'hub-1way-100' }).Count -eq 2 -and $runs[0].extra -eq 'y') 'the failed run ran again; -ExtraEnv reached the runs'
        $table = Get-Content (Join-Path $out 'matrix-summary.txt')
        Assert ($table[0] -like '#*run*group*try*exit*verdict*minutes*folder' -and $table.Count -eq 7 -and $table[-1] -like 'runs 4, attempts 5, passed 4;*') "table:`n$($table -join "`n")"
        Assert (@(Get-Content (Join-Path $out 'matrix-summary.json') -Raw | ConvertFrom-Json).Count -eq 5) 'json rows'
        Assert ((Get-Content (Join-Path $out 'matrix-progress.txt'))[-1] -like '*MATRIX DONE') 'progress file'
        Assert (@(Get-ChildItem $out -Filter '*-a2.console.txt').Count -eq 1) 'a console per attempt'
    } finally {
        Remove-Item -Recurse -Force $out -ErrorAction SilentlyContinue
    }
}

# --- the interpreter ---------------------------------------------------------------------------------------------

Case 'two instances: the host emits a ticket, the guest launches with it, presses wait for the acknowledgement' {
    $io = [FakeIo]::new()
    $io.Script[0] = @((Line 1000 sidecar 'sidecar: SFxT Ember 1.0, Community build'), (Line 3000 sidecar 'online: room ticket abc123'),
        (Line 9000 xlive '[9000] xlive: XSessionStart -> 997'))
    $io.Script[1] = @((Line 500 sidecar 'sidecar: SFxT Ember 1.0, Community build'), (Line 2000 sidecar 'online: joined room abc123 as member 1'))
    $io.NeedVar[1] = 'ticket'
    $host_ = ConvertFrom-E2eFlow -Source host -Text @'
wait sidecar 'SFxT Ember' 10s
emit ticket sidecar 'online: room ticket (\S+)' 10s
press 0x40 x2
wait xlive 'XSessionStart' 20s
shot lobby
'@
    $guest = ConvertFrom-E2eFlow -Source guest -Text @'
expect sidecar 'Community build' 5s
wait sidecar 'joined room ${ticket} ' 10s
press 0x2
'@
    $r = Invoke-E2eFlows -Flows @($host_, $guest) -Io $io -WantedVars 'ticket'
    Assert $r.passed "failed: $($r.failure)"
    Assert ($r.vars.ticket -eq 'abc123') 'the ticket was emitted'
    $launch1 = [long](($io.Events | Where-Object { $_ -like 'i1 launch*' }) -replace '.*@', '')
    Assert ($launch1 -ge 3000) "the guest launched at $launch1, before the ticket"
    $presses = @($io.Events | Where-Object { $_ -like 'i0 press*' })
    Assert ($presses.Count -eq 2) "two host presses: $($presses -join ', ')"
    $t = @($presses | ForEach-Object { [long]($_ -replace '.*@', '') })
    Assert ($t[1] - $t[0] -ge 250) 'the second press waits for the first one to be taken'
    Assert ($io.Events -contains 'i0 shot lobby') 'the shot was taken'
    Assert (@($r.results | Where-Object Status -EQ 'ok').Count -eq 10) "10 steps (2 launches), got $(@($r.results).Count)"
}

Case 'a shot step''s detail says how the picture was taken' {
    $io = [FakeIo]::new()
    $io.Script[0] = @()
    $io.ShotHow = 'print-blank'
    $r = Invoke-E2eFlows -Flows @(, (ConvertFrom-E2eFlow -Source a -Text 'shot lobby')) -Io $io
    Assert $r.passed "failed: $($r.failure)"
    $shot = @($r.results | Where-Object Step -Like '*shot*')
    Assert ($shot.Count -eq 1 -and $shot[0].Detail -eq 'i0\shots\lobby.png (print-blank)') "detail: $($shot.Detail)"
}

Case 'a wait that never matches fails the run with a picture, and stops the other instance' {
    $io = [FakeIo]::new()
    $io.Script[0] = @((Line 100 xlive 'xlive: XSessionCreate flags 0x0000002f'))
    $io.Script[1] = @()
    $a = ConvertFrom-E2eFlow -Source a -Text "wait xlive 'XSessionStart' 5s"
    $b = ConvertFrom-E2eFlow -Source b -Text "wait sidecar 'never' 60s"
    $r = Invoke-E2eFlows -Flows @($a, $b) -Io $io
    Assert (-not $r.passed) 'failed'
    Assert ($r.failure -like "a:1: wait xlive XSessionStart 5s -> timed out after 5 s: matched 0 of 1") "failure: $($r.failure)"
    Assert ($io.Events -contains 'i0 shot fail-a_1') 'a picture of the failed instance'
    Assert ($io.Now -lt 10000) 'the run stopped at the first failure'
}

Case 'waits on one log match in order; xN needs N new lines; expect looks anywhere' {
    $io = [FakeIo]::new()
    $io.Script[0] = @((Line 100 xlive 'XSessionStart'), (Line 200 xlive 'XSessionEnd'), (Line 300 xlive 'XSessionStart'), (Line 900 xlive 'XSessionStart'))
    $steps = ConvertFrom-E2eFlow -Text @'
wait xlive 'XSessionEnd' 5s
expect xlive 'XSessionStart' 1s
wait xlive 'XSessionStart' x2 5s
'@
    $r = Invoke-E2eFlows -Flows @(, $steps) -Io $io
    Assert $r.passed "failed: $($r.failure)"
    # The x2 counts only the starts after the End: the one at 300 and the one at 900.
    Assert ($io.Now -ge 900) "the x2 wait ended at $($io.Now), before the 900 ms line"
    $io = [FakeIo]::new()
    $io.Script[0] = @((Line 100 xlive 'XSessionStart'), (Line 200 xlive 'XSessionEnd'))
    $r = Invoke-E2eFlows -Flows @(, (ConvertFrom-E2eFlow -Text "wait xlive 'XSessionEnd' 5s`nwait xlive 'XSessionStart' 2s")) -Io $io
    Assert (-not $r.passed) 'a line before the cursor does not satisfy a later wait'
}

Case 'a wait after a press needs a line logged after that press; a stale one fails it, expect still sees it' {
    # Run 20261109-0256-m1-2pc-run2: the guest's rematch `wait EB_Lobby` passed in 0.0 s on a line from before its
    # Ready. Here the EB_Lobby line at 200 ms is after the cursor (the 100 ms wait) but before the press (after 300 ms).
    $stale = { @((Line 100 sidecar 'lobby: in the Endless lobby as guest'), (Line 200 sidecar 'flow: EB_Lobby Transit Next'),
        (Line 300 xlive 'XSessionJoinRemote count 1')) }
    $flow = @'
wait   sidecar 'in the Endless lobby' 5s
wait   xlive  'XSessionJoinRemote' 5s
press  0x40
wait   sidecar 'flow: EB_Lobby ' 2s
'@
    $io = [FakeIo]::new()
    $io.Script[0] = & $stale
    $r = Invoke-E2eFlows -Flows @(, (ConvertFrom-E2eFlow -Source f -Text $flow)) -Io $io
    Assert (-not $r.passed) 'the line from before the press passed the wait'
    Assert ($r.failure -like "f:4: wait sidecar 'flow: EB_Lobby ' 2s -> timed out after 2 s: matched 0 of 1 after the last press (1 matching line(s) before it do not count)") "failure: $($r.failure)"

    # The same line logged again after the press passes it, no sooner.
    $io = [FakeIo]::new()
    $io.Script[0] = @(& $stale) + @(Line 1500 sidecar 'flow: EB_Lobby Transit Next')
    $r = Invoke-E2eFlows -Flows @(, (ConvertFrom-E2eFlow -Text $flow)) -Io $io
    Assert $r.passed "failed: $($r.failure)"
    Assert ($io.Now -ge 1500) "the wait passed at $($io.Now), before the line after the press"

    # A remote instance's press reply brings lines logged before the press (TestPc reads its logs first): still stale.
    $io = [FakeIo]::new()
    $io.Script[0] = @((Line 100 sidecar 'lobby: in the Endless lobby as guest'))
    $io.OnPress[0] = @(Line 0 sidecar 'flow: EB_Lobby Transit Next')
    $r = Invoke-E2eFlows -Flows @(, (ConvertFrom-E2eFlow -Text "wait sidecar 'in the Endless lobby' 5s`npress 0x40`nwait sidecar 'flow: EB_Lobby ' 2s")) -Io $io
    Assert (-not $r.passed -and $r.failure -like '*(1 matching line(s) before it do not count)') "a line from the press's own reply passed the wait: $($r.failure)"
    # xN: the floor is the last press of the run, and press 0x0 counts as a press; expect is order-free.
    $io = [FakeIo]::new()
    $io.Script[0] = @((Line 100 sidecar 'lobby: in the Endless lobby'), (Line 400 sidecar 'flow: EB_Battle Transit Next'))
    $r = Invoke-E2eFlows -Flows @(, (ConvertFrom-E2eFlow -Text @'
wait   sidecar 'in the Endless lobby' 5s
press  0x0 x4
expect sidecar 'flow: EB_Battle ' 1s
wait   sidecar 'flow: EB_Battle ' 2s
'@)) -Io $io
    $first = [long](@($io.Events | Where-Object { $_ -like 'i0 press*' })[0] -replace '.*@', '')
    Assert ($first -lt 400) "the first press was written at $first, after the 400 ms line"
    Assert (-not $r.passed -and $r.failure -like "*4: wait sidecar 'flow: EB_Battle ' 2s -> timed out*(1 matching line(s) before it*") "failure: $($r.failure)"
    Assert (@($r.results | Where-Object { $_.Status -eq 'ok' -and $_.Step -like '*expect*' }).Count -eq 1) 'expect saw the line from before the presses'

    # The stale count starts where the log's last wait left off: a line an earlier wait matched is not stale.
    $io = [FakeIo]::new()
    $io.Script[0] = @((Line 100 sidecar 'flow: EB_Lobby Transit Next'))
    $r = Invoke-E2eFlows -Flows @(, (ConvertFrom-E2eFlow -Source f -Text "wait sidecar 'flow: EB_Lobby ' 5s`npress 0x40`nwait sidecar 'flow: EB_Lobby ' 2s")) -Io $io
    Assert ($r.failure -like "f:3: wait sidecar 'flow: EB_Lobby ' 2s -> timed out after 2 s: matched 0 of 1") "the line the first wait used counted as stale: $($r.failure)"
}

Case 'a game that exits fails the step it was on; kill is not an exit' {
    $io = [FakeIo]::new()
    $io.Script[0] = @()
    $io.DiesAt[0] = 1500
    $r = Invoke-E2eFlows -Flows @(, (ConvertFrom-E2eFlow -Source f -Text "wait sidecar 'x' 30s")) -Io $io
    Assert ($r.failure -like '*-> the game exited') "failure: $($r.failure)"
    $io = [FakeIo]::new()
    $io.Script[0] = @((Line 100 sidecar 'e2e: battle 1 start: x'))
    $r = Invoke-E2eFlows -Flows @(, (ConvertFrom-E2eFlow -Text "wait sidecar 'battle 1 start' 5s`nkill")) -Io $io
    Assert ($r.passed -and ($io.Events -match 'i0 kill').Count -eq 1) 'killed on purpose'
}

Case 'a launch that waits for a variable nobody emits times out naming it' {
    $io = [FakeIo]::new()
    $io.Script[0] = @(); $io.Script[1] = @()
    $io.NeedVar[1] = 'ticket'
    $r = Invoke-E2eFlows -Flows @((ConvertFrom-E2eFlow -Text "wait sidecar 'never' 10m"), (ConvertFrom-E2eFlow -Text 'press 0x40')) -Io $io -WantedVars 'ticket' -PollMs 5000
    Assert ($r.failure -like 'i1: launch -> timed out after 180 s: its env still needs ${ticket}') "failure: $($r.failure)"
}

# --- the live side, without a game -------------------------------------------------------------------------------

Case 'the log reader returns complete lines only, across UTF-8 splits and a rewritten log' {
    $file = Join-Path ([IO.Path]::GetTempPath()) "sfxt-reader-$PID.log"
    try {
        $reader = [E2eLogReader]::new($file)
        Assert ($reader.ReadNew().Count -eq 0) 'no file yet'
        $append = { param([byte[]]$b) $fs = [IO.File]::Open($file, 'Append', 'Write', 'ReadWrite'); $fs.Write($b, 0, $b.Length); $fs.Dispose() }
        & $append ([Text.Encoding]::UTF8.GetBytes("first`r`nsec"))
        $got = $reader.ReadNew()
        Assert ($got.Count -eq 1 -and $got[0] -eq 'first') "got: $($got -join '|')"
        $e = [Text.Encoding]::UTF8.GetBytes([string][char]0xE9)   # two bytes, written one at a time
        & $append ([byte[]]@($e[0]))
        Assert ($reader.ReadNew().Count -eq 0) 'half a line is not a line'
        & $append ([byte[]](@($e[1]) + [Text.Encoding]::UTF8.GetBytes("ond`n")))
        $got = $reader.ReadNew()
        Assert ($got.Count -eq 1 -and $got[0] -eq "sec$([char]0xE9)ond") "got: $($got -join '|')"
        [IO.File]::WriteAllText($file, "new`n")   # the sidecar starts a new log
        $got = $reader.ReadNew()
        Assert ($got.Count -eq 1 -and $got[0] -eq 'new') "after a rewrite: $($got -join '|')"
    } finally {
        [IO.File]::Delete($file)
    }
}

Case 'sfxt.env: a ${name} stays until launch, and the launch waits for it' {
    $env = [ordered]@{ SFXT_ROOM = 'join:${ticket}'; SFXT_BOT = '1' }
    Assert ((Format-E2eEnvFile $env $null 'h') -eq "# h`r`nSFXT_ROOM=join:`${ticket}`r`nSFXT_BOT=1`r`n") 'the template as written'
    Assert ($null -eq (Format-E2eEnvFile $env @{} 'h')) 'unknown ticket: not yet'
    Assert ((Format-E2eEnvFile $env @{ ticket = 'node@127.0.0.1:5' } 'h') -like '*SFXT_ROOM=join:node@127.0.0.1:5*') 'filled in'
    Assert ((Get-E2eEnvVars $env) -eq 'ticket') 'the variable it waits for'
}

Case 'plans: hub seats per instance, bridge guests join by ticket, per-seat impairment needs bridges' {
    $m = Read-E2eMatrix
    $out = 'X:\e2e'   # never created: planning touches no files
    $p = Resolve-E2ePlan -Matrix $m -Scenario 'four-rollback' -Cell '50-10-1' -OutDir $out -Stamp 's'
    Assert ($p.run -eq 'X:\e2e\s-four-rollback-50-10-1') "run $($p.run)"
    Assert (@($p.instances).Count -eq 4 -and $p.instances[3].portBase -eq 17300) 'B = 17000 + 100n'
    Assert ($p.instances[0].env.SFXT_ROOM -eq 'host' -and $p.instances[2].env.SFXT_ROOM -eq 'join:${ticket}') 'host and guests'
    Assert ($p.instances[1].env.SFXT_IMPAIR -eq '*:delay=50,jitter=10,loss=1' -and -not $p.instances[1].env.Contains('SFXT_ONLINE_ROLLBACK')) 'impair, and no rollback switch (always on)'
    Assert (@($p.impair).Count -eq 4 -and $p.impair[3].origin -eq '3') 'every bridge impairs at its origin'
    Assert ($p.instances[0].flows -contains 'host-four-rollback.flow' -and $p.instances[1].flows -contains 'guest-four-rollback.flow') 'flow files per role'
    $h = Resolve-E2ePlan -Matrix $m -Scenario 'two-hub' -OutDir $out -Stamp 's'
    Assert ($h.run -eq 'X:\e2e\s-two-hub' -and $h.instances[1].env.SFXT_SEAT -eq '1' -and $h.instances[1].env.SFXT_LINK_PORT -eq '16900') 'hub env'
    Assert (($h.hub.args -join ' ') -eq 'hub --link 16900') 'hub args'
    $m.scenarios['two-hub'].cells = @('clean', 'asym-150')
    Assert-Throws { Resolve-E2ePlan -Matrix $m -Scenario 'two-hub' -Cell 'asym-150' -OutDir $out -Stamp 's' } '*needs a bridge per member*'
    Assert-Throws { Resolve-E2ePlan -Matrix $m -Scenario 'two-hub' -Cell '50-10-1' -OutDir $out -Stamp 's' } "*does not run cell*"
    Assert-Throws { Resolve-E2ePlan -Matrix $m -Scenario 'nope' -OutDir $out -Stamp 's' } "*unknown scenario 'nope'*"
}

Case 'save seed: matrix.json or -SaveSeed, none for a first start, a save in it, the instances own Documents' {
    $m = Read-E2eMatrix
    $p = Resolve-E2ePlan -Matrix $m -Scenario 'two-hub' -OutDir 'X:\e2e' -Stamp 's'
    Assert (@($p.instances | Where-Object { $_.env.SFXT_DOCUMENTS -ne 'instance' -or $_.env.SFXT_SAVE_XUID -ne 'offline' }).Count -eq 0) 'every instance has its own Documents, one offline save'
    Assert ($null -eq (Resolve-E2eSaveSeed -Matrix $m -Plan $p -SaveSeed 'none')) 'none: a first start'
    $tmp = Join-Path ([IO.Path]::GetTempPath()) "sfxt-seed-$PID"
    try {
        $seed = Join-Path $tmp 'seed'
        New-Item -ItemType Directory -Force $seed | Out-Null
        Assert-Throws { Resolve-E2eSaveSeed -Matrix $m -Plan $p -SaveSeed $seed } '*no save seed in*Save-E2eSeed.ps1*'
        $save = Join-Path $seed 'CAPCOM\SFTK\savedata\1000100010001000'
        New-Item -ItemType Directory -Force $save | Out-Null
        Set-Content (Join-Path $save 'save.dat') 'save'
        Set-Content (Join-Path $seed 'CAPCOM\SFTK\config.ini') 'config'
        Assert ((Resolve-E2eSaveSeed -Matrix $m -Plan $p -SaveSeed $seed) -eq (Resolve-Path $seed).Path) 'the seed given'
        $m.saveSeed.dir = $seed
        Assert ((Resolve-E2eSaveSeed -Matrix $m -Plan $p) -eq (Resolve-Path $seed).Path) "matrix.json's seed"
        $p.instances[1].env.SFXT_DOCUMENTS = 'player'
        Assert-Throws { Resolve-E2eSaveSeed -Matrix $m -Plan $p } '*SFXT_DOCUMENTS=instance*instance 1*'
        $data = Join-Path $tmp 'i0\data'
        Copy-E2eSaveSeed -Seed $seed -Data $data
        Assert (Test-Path (Join-Path $data 'documents\CAPCOM\SFTK\savedata\1000100010001000\save.dat')) 'the save, under <data>\documents'
        Assert ((Get-Content (Join-Path $data 'documents\CAPCOM\SFTK\config.ini')) -eq 'config') 'the config beside it'
    } finally {
        Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
    }
}

Case 'plans: two-pc puts the guest on the test PC, with its data there and no loopback-only bridge' {
    $m = Read-E2eMatrix
    $p = Resolve-E2ePlan -Matrix $m -Scenario 'two-pc' -OutDir 'X:\e2e' -Stamp 's'
    Assert ($p.instances[0].machine -eq 'dev' -and -not $p.instances[0].remote) 'the host is on DEV'
    $g = $p.instances[1]
    Assert ($g.machine -eq 'testpc' -and $g.remote.ssh -eq 'fraccie@192.168.0.189') "guest machine $($g.machine)"
    Assert ($g.remote.data -eq 'E:\GAMES\sfxt-bin\e2e\s-two-pc\i1\data' -and $g.env.SFXT_DATA_DIR -eq $g.remote.data) "data $($g.env.SFXT_DATA_DIR)"
    # The package on the test PC: one fixed folder per instance, the path its firewall rule names (not the run's).
    Assert ($g.remote.bin -eq 'E:\GAMES\sfxt-bin\e2e\bin\i1') "bin $($g.remote.bin)"
    $rule = Get-E2eBridgeRuleScript -Bin $g.remote.bin -Index 1
    Assert ($rule.Contains("'E:\GAMES\sfxt-bin\e2e\bin\i1\sfxt-bridge.exe'") -and $rule -match '-Protocol UDP' -and $rule -match '-Profile Private' -and $rule -match 'SfxtEmberBridgeE2e-i1') 'the rule allows that bridge, UDP, Private'
    [void][scriptblock]::Create($rule)   # it parses
    Assert ($g.env.SFXT_ROOM -eq 'join:${ticket}' -and -not $g.env.Contains('SFXT_BRIDGE_ARGS')) 'joins by ticket, not --local'
    Assert ($p.instances[0].env.SFXT_DATA_DIR -eq 'X:\e2e\s-two-pc\i0\data') 'the host data stays local'
    $m.scenarios['two-pc'].transport = 'hub'
    Assert-Throws { Resolve-E2ePlan -Matrix $m -Scenario 'two-pc' -OutDir 'X:\e2e' -Stamp 's' } '*need bridges*'
    $m.scenarios['two-pc'].transport = 'bridge'
    $m.scenarios['two-pc'].machines = @('dev', 'nowhere')
    Assert-Throws { Resolve-E2ePlan -Matrix $m -Scenario 'two-pc' -OutDir 'X:\e2e' -Stamp 's' } "*no machine 'nowhere'*"
}

Case 'plans: testpc-4 runs four games and the hub on the test PC, each game in its own copy and tile' {
    $m = Read-E2eMatrix
    $p = Resolve-E2ePlan -Matrix $m -Scenario 'testpc-4' -Cell 'hub-seats' -OutDir 'X:\e2e' -Stamp 's'
    Assert (@($p.instances | Where-Object { $_.machine -eq 'testpc' -and $_.remote }).Count -eq 4) 'four games on the test PC'
    Assert (($p.instances | ForEach-Object { $_.remote.gameDir }) -join '|' -eq 'E:\GAMES\sfxt-bin\inst0|E:\GAMES\sfxt-bin\inst1|E:\GAMES\sfxt-bin\inst2|E:\GAMES\sfxt-bin\inst3') 'a game copy each'
    Assert ($p.instances[3].remote.gameSource -like 'F:\*PC Fix v1.2*') 'copies of the Complete PC Fix v1.2 install'
    Assert (($p.instances[3].remote.tile -join ',') -eq '1280,720,1280,720' -and ($p.instances[1].remote.tile -join ',') -eq '1280,0,1280,720') 'tiles 2x2'
    Assert ($p.instances[2].env.SFXT_ROOM -eq 'hub' -and $p.instances[2].env.SFXT_SEAT -eq '2' -and -not $p.instances[2].env.Contains('SFXT_ONLINE_ROLLBACK')) 'hub seat, no rollback switch (always on)'
    Assert (-not $p.instances[1].env.Contains('SFXT_IMPAIR')) 'the hub impairs, not the games'
    Assert ($p.hub.remote.machine -eq 'testpc' -and $p.hub.remote.exe -eq 'E:\GAMES\sfxt-bin\e2e\bin\i0\sfxt-bridge.exe') 'the hub runs there'
    Assert (($p.hub.args -join ' ') -like 'hub --link 16900 --impair 1:delay=50*;3:delay=150* --seed 7') "hub args: $($p.hub.args -join ' ')"
    Assert (@($p.instances | Where-Object { $_.flows -contains 'member-roombattle3.flow' }).Count -eq 4) 'one room flow on every seat'
    Assert ($p.instances[3].env.SFXT_ROOM_AUTO_READY -eq '1') 'the room readies every seat by itself'
    Assert ($p.windowedConfig -like '*config-windowed.ini') 'windowed'
    [void][scriptblock]::Create((Get-E2eGameCopyScript -Source 'F:\a' -GameDir 'E:\b' -Links 'archive', 'XLiveLessNess\dlc' -Files 'SFTK.exe'))
    $flows = Get-E2eFlows -Matrix $m -Plan $p -FlowDir (Join-Path $root 'scripts\e2e\flows')
    Assert (@($flows).Count -eq 4) 'the room flows parse'
    $m.scenarios['testpc-4'].machines = @('testpc', 'testpc', 'dev', 'testpc')
    Assert-Throws { Resolve-E2ePlan -Matrix $m -Scenario 'testpc-4' -OutDir 'X:\e2e' -Stamp 's' } '*need bridges*'
}

Case 'game copies: the old compat stub is taken out of a copy, never out of the source (COMPAT, BUILD_PLAN D23)' {
    $m = Read-E2eMatrix
    $ic = $m.machines['testpc'].instances
    Assert (@($ic.absent) -contains 'sfxt_xlive_compat.dll' -and -not (@($ic.files) -contains 'sfxt_xlive_compat.dll')) 'no copy gets the stub'
    $tmp = Join-Path ([IO.Path]::GetTempPath()) "sfxt-copy-$PID"
    try {
        $source = Join-Path $tmp 'source'; $copy = Join-Path $tmp 'copy'
        New-Item -ItemType Directory -Force (Join-Path $source 'archive'), $copy | Out-Null
        Set-Content (Join-Path $source 'SFTK.exe') 'exe'
        Set-Content (Join-Path $source 'sfxt_xlive_compat.dll') 'stub'
        Set-Content (Join-Path $copy 'sfxt_xlive_compat.dll') 'stub'   # an older copy made when the list had it
        $out = & ([scriptblock]::Create((Get-E2eGameCopyScript -Source $source -GameDir $copy -Links 'archive' -Files 'SFTK.exe' -Absent @($ic.absent))))
        Assert ($out -contains 'removed sfxt_xlive_compat.dll') "removed: $($out -join ' | ')"
        Assert (-not (Test-Path (Join-Path $copy 'sfxt_xlive_compat.dll'))) 'gone from the copy'
        Assert (Test-Path (Join-Path $source 'sfxt_xlive_compat.dll')) 'the source untouched'
        Assert (Test-Path (Join-Path $copy 'SFTK.exe')) 'the copy made'
        $again = & ([scriptblock]::Create((Get-E2eGameCopyScript -Source $source -GameDir $copy -Links 'archive' -Files 'SFTK.exe' -Absent @($ic.absent))))
        Assert (($again -join ' ') -eq "copy kept $copy") "kept: $($again -join ' | ')"
    } finally { Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue }
}
Case 'testpc-4 mirror: one round trip brings every game''s state, tagged per instance' {
    $tmp = Join-Path ([IO.Path]::GetTempPath()) "sfxt-testpc4-$PID"
    try {
        $p = Resolve-E2ePlan -Matrix (Read-E2eMatrix) -Scenario 'testpc-4' -OutDir $tmp -Stamp 's'
        foreach ($i in 0..3) { New-Item -ItemType Directory -Force (Join-Path $p.run "i$i\data") | Out-Null }
        $io = [FakeTwoPcIo]::new($p.run, $p)
        foreach ($i in 0..3) { $r = $io.Remote[$i]; $r.Launched = $true; $r.Alive = $true; $r.LastSyncOkMs = 0 }
        $io.Replies.Enqueue(((0..3 | ForEach-Object { "I$_ " + (StateReply 0 "line$_`n") }) -join "`n"))
        $io.Sync($io.Remote[2], $true)
        Assert ($io.Scripts.Count -eq 1) "$($io.Scripts.Count) calls"
        foreach ($i in 0..3) { Assert ([IO.File]::ReadAllText((Join-Path $p.run "i$i\data\xlive.log")) -eq "line$i`n") "i$i mirrored" }
        $io.Now += 300
        $io.Sync($io.Remote[0], $false)
        Assert ($io.Scripts.Count -eq 1) 'every one was synced: no call within the period'
        # A game whose line is missing counts a failure of its own; the others are mirrored.
        $io.Now += 1000
        $io.Replies.Enqueue(((0, 1, 3 | ForEach-Object { "I$_ " + (StateReply 5 "more$_`n") }) -join "`n"))
        $io.Sync($io.Remote[0], $true)
        Assert ($io.Remote[2].SyncFailures -eq 1 -and $io.Remote[3].SyncFailures -eq 0) 'per-instance failures'
        # The tile request rides the state script once the game's pid is known.
        $io.Remote[1].GamePid = 42; $io.Remote[1].ShotAgent = $true
        Assert ($io.StateScript($io.Remote[1]) -like "*tile.req*rect = @(1280, 0, 1280, 720)*") 'tile request'
        Assert ($io.StateScript($io.Remote[0]) -notlike '*tile.req*') 'no pid yet: no request'
    } finally {
        Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
    }
}

Case 'test PC helpers: WSL paths and the lock file' {
    Assert ((ConvertTo-E2eWslPath 'C:\Users\a b\x.txt') -eq '/mnt/c/Users/a b/x.txt') 'WSL path'
    $lock = Join-Path ([IO.Path]::GetTempPath()) "sfxt-lock-$PID"
    try {
        Enter-E2eLock -Path $lock -Owner 'test'
        Assert ((Get-Content $lock -Raw) -like 'test *') 'the lock names its owner'
        Assert-Throws { Enter-E2eLock -Path $lock -RetrySeconds 0 -MaxMinutes 0 } '*still held*'
        Exit-E2eLock $lock
        Assert (-not (Test-Path $lock)) 'released'
    } finally {
        Exit-E2eLock $lock
    }
}

Case 'two-pc mirror: a failed ssh keeps the last state, five in a row or 15 s without one fail the run' {
    $tmp = Join-Path ([IO.Path]::GetTempPath()) "sfxt-twopc-$PID"
    try {
        $p = Resolve-E2ePlan -Matrix (Read-E2eMatrix) -Scenario 'two-pc' -OutDir $tmp -Stamp 's'
        foreach ($i in 0, 1) { New-Item -ItemType Directory -Force (Join-Path $p.run "i$i\data") | Out-Null }
        $io = [FakeTwoPcIo]::new($p.run, $p)
        $r = $io.Remote[1]
        $r.Launched = $true; $r.Alive = $true; $r.LastSyncOkMs = 0
        $mirror = Join-Path $p.run 'i1\data\xlive.log'
        $io.Replies.Enqueue((StateReply 0 "a`n"))
        $io.Sync($r, $true)
        Assert ([IO.File]::ReadAllText($mirror) -eq "a`n" -and $r.GamePid -eq 42 -and $r.Offsets['xlive.log'] -eq 2) 'mirrored'
        for ($n = 1; $n -le 4; $n++) { $io.Now += 1000; $io.Replies.Enqueue($null); $io.Sync($r, $true) }
        Assert ($r.SyncFailures -eq 4 -and $r.Alive -and [IO.File]::ReadAllText($mirror) -eq "a`n") 'four failures keep the state'
        $io.Now += 1000; $io.Replies.Enqueue($null)
        Assert-Throws { $io.Sync($r, $true) } '*no mirror for 5 tries*'
        $io.Now += 1000; $io.Replies.Enqueue((StateReply 2 "b`n"))
        $io.Sync($r, $true)
        Assert ($r.SyncFailures -eq 0 -and [IO.File]::ReadAllText($mirror) -eq "a`nb`n") 'a good one resets the count'
        $io.Now += 16000; $io.Replies.Enqueue($null)
        Assert-Throws { $io.Sync($r, $true) } '*no mirror for 1 tries (16000 ms)*'
        $io.Now += 100
        $io.Sync($r, $false)   # throttled: no call
        Assert ($io.Replies.Count -eq 0 -and $io.Scripts.Count -eq 8) "throttle: $($io.Scripts.Count) calls"
    } finally {
        Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
    }
}

Case 'two-pc: a press is one round trip with the state, and a drop marks from a fresh mirror' {
    $tmp = Join-Path ([IO.Path]::GetTempPath()) "sfxt-twopc-$PID"
    try {
        $p = Resolve-E2ePlan -Matrix (Read-E2eMatrix) -Scenario 'two-pc' -OutDir $tmp -Stamp 's'
        foreach ($i in 0, 1) { New-Item -ItemType Directory -Force (Join-Path $p.run "i$i\data") | Out-Null }
        $io = [FakeTwoPcIo]::new($p.run, $p)
        $r = $io.Remote[1]
        $r.Launched = $true; $r.Alive = $true; $r.LastSyncOkMs = 0
        $io.Replies.Enqueue((StateReply 0 "x1`n" $true))
        $io.WritePress(1, '0x40')
        Assert ($io.Scripts.Count -eq 1 -and $io.Scripts[0] -like "*press.txt*0x40*ConvertTo-Json*") 'one call writes and syncs'
        $s = $io.Scripts[0]
        Assert ($s.IndexOf('$fs.Read(') -ge 0 -and $s.IndexOf('$fs.Read(') -lt $s.IndexOf('WriteAllText(')) 'the logs it returns are read before the press is written'
        Assert ($r.PressPending -and $r.Offsets['xlive.log'] -eq 3) 'its state is taken'
        Assert ($io.PressPending(1) -and $io.Scripts.Count -eq 1) 'the next look within SyncMs is that state'
        # The host (local i0) is dropped 100 ms later: i1's mark counts the line its mirror gains in that forced sync.
        $io.Now += 100
        $io.Replies.Enqueue((StateReply 3 "x2`n"))
        $io.Kill(0)
        Assert ($io.Scripts.Count -eq 2 -and $io.Instances[1].DropXliveMark -eq 2) "i1 mark $($io.Instances[1].DropXliveMark)"
        # The remote guest is dropped: the local host's mark is taken (no xlive.log yet: 0), then its game is stopped.
        $io.Replies.Enqueue('')
        $io.Kill(1)
        Assert ($io.Instances[0].DropXliveMark -eq 0 -and $io.Instances[1].Dropped -and $r.Killed) 'remote drop marks the others'
        Assert ($io.Scripts[-1] -like 'Stop-Process -Id 42*') "stop: $($io.Scripts[-1])"
    } finally {
        Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
    }
}

Case 'two-pc shots: the launch starts the shot agent first, a shot is one request to it, no answer is no picture' {
    $tmp = Join-Path ([IO.Path]::GetTempPath()) "sfxt-twopc-$PID"
    try {
        $p = Resolve-E2ePlan -Matrix (Read-E2eMatrix) -Scenario 'two-pc' -OutDir $tmp -Stamp 's'
        foreach ($i in 0, 1) { New-Item -ItemType Directory -Force (Join-Path $p.run "i$i\data"), (Join-Path $p.run "i$i\bin") | Out-Null }
        $io = [FakeTwoPcIo]::new($p.run, $p)
        $io.Replies.Enqueue("shot agent up`npid 77")
        Assert ($io.Launch(1, @{ ticket = 't' })) 'launched'
        $s = $io.Scripts[0]
        $agent = $s.IndexOf("Register-ScheduledTask -TaskName 'SfxtE2eShot1'")
        $game = $s.IndexOf("Register-ScheduledTask -TaskName 'SfxtE2e1'")
        Assert ($agent -ge 0 -and $game -gt $agent) 'the agent task is registered before the game task'
        Assert ($s -like "*`$queue = '*\i1\tools\queue'*'--headless pwsh.exe*ShotAgent.ps1*-Queue*-Log*\i1\data'*'shot-agent.log'*-Execute 'conhost.exe'*") 'headless, with its queue, logging to data\shot-agent.log'
        Assert ($io.Remote[1].LauncherPid -eq 77) "launcher pid $($io.Remote[1].LauncherPid)"
        Assert ($io.Remote[1].ShotAgent) "'shot agent up' marks the agent"
        $io.Remote[1].GamePid = 42
        $io.Replies.Enqueue('shot: none')
        Assert (-not $io.Shot(1, 'lobby')) 'no window: no picture'
        Assert ($io.Scripts[1] -like "*01-lobby.req*pid = 42*\i1\data\shots\01-lobby.png*") "request: $($io.Scripts[1])"
        Assert ($io.Scripts[1] -notlike '*ScheduledTask*') 'a shot starts no task'
        $io.Replies.Enqueue($null)
        Assert (-not $io.Shot(1, 'lobby-after-1') -and $io.Instances[1].Shots -eq 2) 'a failed call is no picture and keeps the numbering'
        Assert ($io.Remote[1].ShotAgent) 'a failed ssh call is not the agent''s'
        # An agent that stops answering costs one wait: the shots after it make no call.
        $io.Replies.Enqueue('shot: no answer from the agent in 15 s')
        Assert (-not $io.Shot(1, 'a')) 'no answer: no picture'
        Assert (-not $io.Remote[1].ShotAgent) 'no answer clears the agent'
        $calls = $io.Scripts.Count
        Assert (-not $io.Shot(1, 'b') -and $io.Scripts.Count -eq $calls -and $io.Instances[1].Shots -eq 4) 'no agent: no call, the numbering kept'
    } finally {
        Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
    }
}

Case 'two-pc shots: an agent that did not start makes no shot call' {
    $tmp = Join-Path ([IO.Path]::GetTempPath()) "sfxt-twopc-noagent-$PID"
    try {
        $p = Resolve-E2ePlan -Matrix (Read-E2eMatrix) -Scenario 'two-pc' -OutDir $tmp -Stamp 's'
        foreach ($i in 0, 1) { New-Item -ItemType Directory -Force (Join-Path $p.run "i$i\data"), (Join-Path $p.run "i$i\bin") | Out-Null }
        $io = [FakeTwoPcIo]::new($p.run, $p)
        $io.Replies.Enqueue("shot agent missing`npid 77")
        Assert ($io.Launch(1, @{ ticket = 't' })) 'the game starts without its agent'
        Assert (-not $io.Remote[1].ShotAgent) 'no agent'
        $io.Remote[1].GamePid = 42
        Assert (-not $io.Shot(1, 'main-menu') -and $io.Scripts.Count -eq 1 -and $io.Instances[1].Shots -eq 1) 'no call, numbered'
    } finally {
        Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
    }
}

Case 'ShotAgent.ps1 answers a request for a process with no window, and stops on the stop file' {
    $queue = Join-Path ([IO.Path]::GetTempPath()) "sfxt-shotagent-$PID"
    $agent = Start-Process pwsh -ArgumentList '-NoProfile', '-NonInteractive', '-File', (Join-Path $root 'scripts\e2e\ShotAgent.ps1'), '-Queue', $queue -WindowStyle Hidden -PassThru
    try {
        $until = [DateTime]::UtcNow.AddSeconds(30)
        while (-not (Test-Path (Join-Path $queue 'agent.pid')) -and [DateTime]::UtcNow -lt $until) { Start-Sleep -Milliseconds 100 }
        Assert ((Get-Content (Join-Path $queue 'agent.pid')) -eq $agent.Id) 'agent.pid names the agent'
        # pid 4 (System) has no window.
        [IO.File]::WriteAllText((Join-Path $queue 'x.req.tmp'), (@{ pid = 4; path = (Join-Path $queue 'x.png') } | ConvertTo-Json))
        [IO.File]::Move((Join-Path $queue 'x.req.tmp'), (Join-Path $queue 'x.req'))
        $done = Join-Path $queue 'x.done'
        $until = [DateTime]::UtcNow.AddSeconds(15)
        while (-not (Test-Path $done) -and [DateTime]::UtcNow -lt $until) { Start-Sleep -Milliseconds 100 }
        Assert ((Get-Content $done -Raw) -eq 'none') "answer: $(Get-Content $done -Raw -ErrorAction SilentlyContinue)"
        Assert (-not (Test-Path (Join-Path $queue 'x.req'))) 'the request is consumed'
        Set-Content (Join-Path $queue 'stop') stop
        Assert ($agent.WaitForExit(5000)) 'the agent stops on the stop file'
        $log = Get-Content (Join-Path $queue 'agent.log') -Raw
        Assert ($log -like "*agent $($agent.Id) up*x -> none*agent $($agent.Id) exits*") "without -Log it logs to <Queue>\agent.log, to its exit: $log"
    } finally {
        if (-not $agent.HasExited) { $agent.Kill() }
        Remove-Item -Recurse -Force $queue -ErrorAction SilentlyContinue
    }
}

# The bridge as built (scripts\build.ps1), or the one SFXT_BRIDGE_EXE names.
$bridgeExe = if ($env:SFXT_BRIDGE_EXE) { $env:SFXT_BRIDGE_EXE } else { Join-Path $root 'out\bridge\release\sfxt-bridge.exe' }

Case 'Stop-E2eBridge.ps1: a hidden bridge leaves on Ctrl+C, and its STATS reach the tee while its parent lives' {
    if (-not (Test-Path -LiteralPath $bridgeExe)) { Write-Host "     skipped: no $bridgeExe (build it, or set SFXT_BRIDGE_EXE)"; return }
    $dir = Join-Path ([IO.Path]::GetTempPath()) "sfxt-bridgestop-$PID"
    New-Item -ItemType Directory -Force $dir | Out-Null
    # The parent stands in for the game: a hidden bridge on pipes, its stdout teed to bridge.log, its stdin kept open.
    function Start-Parent([int]$Base, [string]$Log) {
        $psi = [System.Diagnostics.ProcessStartInfo]::new('pwsh')
        foreach ($a in '-NoProfile', '-NonInteractive', '-File', (Join-Path $PSScriptRoot 'fake_bridge_parent.ps1'), '-Bridge', $bridgeExe,
            '-BridgeLog', $Log, '-BridgeArgs', "host --base $Base --local") { $psi.ArgumentList.Add($a) }
        $psi.UseShellExecute = $false
        $psi.CreateNoWindow = $true
        [System.Diagnostics.Process]::Start($psi)
    }
    $parent = $null
    try {
        # A base no other test of this ctest run takes (I4: B to B+15); another one if a port of it is taken.
        for ($try = 0; $try -lt 3; $try++) {
            if ($parent -and -not $parent.HasExited) { $parent.Kill($true) }
            $log = Join-Path $dir "bridge-$try.log"
            $parent = Start-Parent (20000 + (($PID + 337 * $try) % 1000) * 16) $log
            $until = [DateTime]::UtcNow.AddSeconds(30)
            $up = $false
            while (-not $up -and [DateTime]::UtcNow -lt $until) {
                $lines = @(Get-Content $log -ErrorAction SilentlyContinue)
                $up = [bool]@($lines -like 'LINK *').Count
                if (-not $up -and @($lines -like '(bridge exited*').Count) { break }
                if (-not $up) { Start-Sleep -Milliseconds 100 }
            }
            if ($up) { break }
        }
        Assert $up "the bridge did not come up: $(Get-Content $log -Raw -ErrorAction SilentlyContinue)"
        $bridge = Get-CimInstance Win32_Process -Filter "Name='sfxt-bridge.exe' AND ParentProcessId=$($parent.Id)"
        Assert ([bool]$bridge) 'the bridge runs under the parent'
        $out = & pwsh -NoProfile -NonInteractive -File (Join-Path $root 'scripts\e2e\Stop-E2eBridge.ps1') -GamePid $parent.Id -BridgeLog $log -Log (Join-Path $dir 'stop.log')
        Assert ($LASTEXITCODE -eq 0) "exit $LASTEXITCODE`n$($out -join "`n")"
        Assert ($out -contains "bridge $($bridge.ProcessId): Ctrl+C sent" -and $out -contains "bridge $($bridge.ProcessId): exited") ($out -join "`n")
        Assert ($out -contains 'bridge.log: 1 new STATS line(s), 1 wanted' -and $out[-1] -eq 'done exit 0') ($out -join "`n")
        Assert ([bool]@(@(Get-Content $log) -match '^STATS sent \d+ dropped \d+ delayed_ms_mean [0-9.]+$').Count) "bridge.log: $(Get-Content $log -Raw)"
        Assert (-not $parent.HasExited) 'the parent (the game) is left running: the harness stops it after'
        Assert ((Get-Content (Join-Path $dir 'stop.log'))[-1] -eq 'done exit 0') '-Log has the same report, done last'
        # Nothing left to stop: no bridge, exit 0.
        $out = & pwsh -NoProfile -NonInteractive -File (Join-Path $root 'scripts\e2e\Stop-E2eBridge.ps1') -GamePid $parent.Id -BridgeLog $log
        Assert ($LASTEXITCODE -eq 0 -and $out -contains "no bridge under pid $($parent.Id)") ($out -join "`n")
    } finally {
        # The whole tree: the parent and the bridge it started.
        if ($parent -and -not $parent.HasExited) { $parent.Kill($true) }
        Remove-Item -Recurse -Force $dir -ErrorAction SilentlyContinue
    }
}

Case 'two-pc: the end asks the test PC''s bridge to leave through a task in its desktop session, not a dropped one' {
    $tmp = Join-Path ([IO.Path]::GetTempPath()) "sfxt-twopc-stop-$PID"
    try {
        $p = Resolve-E2ePlan -Matrix (Read-E2eMatrix) -Scenario 'm3-2pc-imp' -Cell 'loss-2' -OutDir $tmp -Stamp 's'
        foreach ($i in 0, 1) { New-Item -ItemType Directory -Force (Join-Path $p.run "i$i\data") | Out-Null }
        $io = [FakeTwoPcIo]::new($p.run, $p)
        $r = $io.Remote[1]
        $r.Launched = $true; $r.Alive = $true; $r.GamePid = 42
        $io.Replies.Enqueue("bridge 77: Ctrl+C sent`nbridge 77: exited`nbridge.log: 1 new STATS line(s), 1 wanted`ndone exit 0")
        # The local host has no game here (no launcher): only the remote one is asked.
        $io.StopBridges()
        Assert ($io.Scripts.Count -eq 1) "$($io.Scripts.Count) remote calls"
        $s = $io.Scripts[0]
        Assert ($s -like "*New-ScheduledTaskPrincipal -UserId 'fraccie' -LogonType Interactive*") 'in the desktop session'
        Assert ($s -like "*-Execute 'conhost.exe'*--headless pwsh.exe*\i1\tools\Stop-E2eBridge.ps1*-GamePid 42*-BridgeLog*\i1\data\bridge.log*-Log*\i1\data\bridge-stop.log*") "the helper on the game: $s"
        Assert ($s -like "*Register-ScheduledTask -TaskName 'SfxtE2eStop1'*Start-ScheduledTask*'done exit *'*Unregister-ScheduledTask -TaskName 'SfxtE2eStop1'*") 'waits for its report, then removes the task'
        # A dropped (killed) remote instance stands for a crash: its bridge is not asked.
        $r.Killed = $true
        $io.StopBridges()
        Assert ($io.Scripts.Count -eq 1) 'no call for a dropped instance'
    } finally {
        Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
    }
}

Case 'the lobby-after pictures wait for the lobby: XSessionModify after the battle''s XSessionEnd' {
    foreach ($f in 'host-two', 'guest-two', 'host-rematch', 'guest-rematch') {
        $steps = @(ConvertFrom-E2eFlow -Source "$f.flow" -Text (Get-Content (Join-Path $root "scripts\e2e\flows\$f.flow") -Raw))
        $shot = @(0..($steps.Count - 1) | Where-Object { $steps[$_].Kind -eq 'Shot' -and $steps[$_].Name -like 'lobby-after-*' })
        Assert ($shot.Count -eq 1) "$f has one lobby-after shot"
        $waits = @(0..($shot[0] - 1) | Where-Object { $steps[$_].Kind -eq 'Wait' })
        $end, $modify = $waits[-2], $waits[-1]
        Assert ($steps[$end].Log -eq 'xlive' -and $steps[$end].Pattern -like 'XSessionEnd*') "$f waits for the End"
        Assert ($steps[$modify].Log -eq 'xlive' -and $steps[$modify].Pattern -like 'XSessionModify*') "$f then the Modify, the last wait before the picture"
    }
}

Case 'Invoke-E2e.ps1, Test-E2eVerdict.ps1 and Invoke-E2eMatrix.ps1: every command and type they name resolves from their using modules' {
    foreach ($s in 'Invoke-E2e.ps1', 'Test-E2eVerdict.ps1', 'Invoke-E2eMatrix.ps1') {
        $out = & pwsh -NoProfile -File (Join-Path $PSScriptRoot 'script_names.ps1') -Script (Join-Path $root "scripts\e2e\$s")
        Assert ($LASTEXITCODE -eq 0) "$s`n$($out -join "`n")"
    }
}

Case 'the M1 flows parse for the scenarios that run them' {
    $m = Read-E2eMatrix
    foreach ($name in 'two-hub', 'two-pc') {
        $p = Resolve-E2ePlan -Matrix $m -Scenario $name -OutDir 'X:\e2e' -Stamp 's'
        $flows = Get-E2eFlows -Matrix $m -Plan $p -FlowDir (Join-Path $root 'scripts\e2e\flows')
        Assert (@($flows).Count -eq 2 -and @($flows[0]).Count -gt 10 -and @($flows[1]).Count -gt 10) "$name flows"
    }
    $p = Resolve-E2ePlan -Matrix $m -Scenario 'lobby-pc' -OutDir 'X:\e2e' -Stamp 's'
    Assert (@($p.instances).Count -eq 1 -and $p.instances[0].remote) 'lobby-pc: one game, on the test PC'
    $flows = Get-E2eFlows -Matrix $m -Plan $p -FlowDir (Join-Path $root 'scripts\e2e\flows')
    Assert (@($flows[0] | Where-Object Kind -EQ 'Shot').Count -ge 3) 'lobby-pc pictures'
}

# --- the dry run -------------------------------------------------------------------------------------------------

# The processes whose executable or command line names $Marker. Everything a run starts carries its own folders: the
# hub's cmd.exe and bridge, each launcher (from <run>\iN\bin, with --game), and the launcher's SFTK (from the game
# dir). Matching on them, not on names and start times, keeps out the bridges other tests in the same ctest run start.
function Get-ProcessesNaming([string]$Marker) {
    # The marker is sfxt-dryrun-<pid>-<8 hex>: no _, %, [, quote or backslash, so it needs no WQL escaping.
    @(Get-CimInstance Win32_Process -Filter "CommandLine LIKE '%$Marker%' OR ExecutablePath LIKE '%$Marker%'")
}

# HOOKS: the room scenarios on the test PC run with SFXT_LOBBY=hooks, lobby-pc walks with SFXT_TRACE_CREATE;
# 2V2: testpc-4-2v2's SFXT_ROOM_MODE, testpc-3-challenger's SFXT_BOT_IDLE per seat (envBySeat). E2E-SPEED: a delay cell's
# one match (testpc-4/hub-seats), and a two-game run in instance group b (its slots, ports, hub link, tiles and lock).
# An entry is scenario[/cell[/group]]; its file is expected\<scenario>[-<cell>][-<group>]-dryrun.txt.
foreach ($entry in 'two-hub', 'two-pc', 'testpc-2', 'testpc-3', 'testpc-4', 'testpc-4-2v2', 'testpc-3-challenger', 'lobby-pc', 'testpc-4/hub-seats', 'testpc-2/hub-seats/b') {
    $scenario, $cell, $group = $entry -split '/'
    $file = (@($scenario, $cell, $group) | Where-Object { $_ }) -join '-'
    Case "Invoke-E2e.ps1 -DryRun $entry matches tests/e2e/expected/$file-dryrun.txt" {
        # A folder name no other process can carry, so finding it in a process means this dry run started that process.
        $marker = "sfxt-dryrun-$PID-$([guid]::NewGuid().ToString('N').Substring(0, 8))"
        $tmp = Join-Path ([IO.Path]::GetTempPath()) $marker
        try {
            # The check sees a process that names the marker (a control, so a broken check cannot pass by finding nothing).
            $probe = Start-Process -FilePath $env:ComSpec -ArgumentList '/d', '/k', "rem $marker" -WindowStyle Hidden -PassThru
            try {
                $seen = $false
                for ($n = 0; $n -lt 50 -and -not $seen; $n++) {
                    $seen = @(Get-ProcessesNaming $marker | Where-Object ProcessId -EQ $probe.Id).Count -gt 0
                    if (-not $seen) { Start-Sleep -Milliseconds 100 }
                }
                Assert $seen "the process check does not see pid $($probe.Id), which names $marker"
            } finally {
                Stop-Process -Id $probe.Id -Force -ErrorAction SilentlyContinue
                $probe.WaitForExit(5000) | Out-Null
            }
            Assert (-not (Get-ProcessesNaming $marker)) 'the control process is still running'
            # A package with the files a run needs; their content does not matter to the folder layout.
            $pkg = Join-Path $tmp 'package'
            New-Item -ItemType Directory -Force $pkg | Out-Null
            foreach ($f in 'sfxt-ember-launcher.exe', 'SfxtSidecar.dll', 'sfxt-bridge.exe', 'xlive.dll') { Set-Content (Join-Path $pkg $f) $f }
            $more = @(if ($cell) { '-Cell', $cell }) + @(if ($group) { '-Group', $group })
            $out = & pwsh -NoProfile -File (Join-Path $root 'scripts\e2e\Invoke-E2e.ps1') -Scenario $scenario @more -DryRun -Package $pkg `
                -OutDir (Join-Path $tmp 'e2e') -GameDir (Join-Path $tmp 'game') -Stamp 20260101-000000
            Assert ($LASTEXITCODE -eq 0) "exit $LASTEXITCODE`n$($out -join "`n")"
            $listing = @($out | Where-Object { $_ -notlike 'dry run:*' })
            $expected = Join-Path $PSScriptRoot "expected\$file-dryrun.txt"
            if ($Update) { Set-Content $expected $listing; Write-Host "     wrote $expected" }
            $want = @(Get-Content $expected)
            $diff = Compare-Object $want $listing -SyncWindow 0 | ForEach-Object { "$($_.SideIndicator) $($_.InputObject)" }
            Assert (-not $diff) "the dry run differs (<= expected, => now; -Update to accept):`n$($diff -join "`n")"
            # The game dir is under the marker too, so even an SFTK the dry run started would be found by its path.
            $started = Get-ProcessesNaming $marker
            Assert (-not $started) "nothing was started, but: $(($started | ForEach-Object { "$($_.ProcessId) $($_.Name)" }) -join ', ')"
        } finally {
            Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
        }
    }
}

if ($failed.Count) { Write-Host "harness tests: $($failed.Count) failed: $($failed -join '; ')"; exit 1 }
Write-Host 'harness tests: all passed'
exit 0
