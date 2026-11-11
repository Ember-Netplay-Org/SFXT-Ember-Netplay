#Requires -Version 7.2
# SfxtE2eVerdict: the e2e verdict (scripts/e2e/Verdict.psm1, Test-E2eVerdict.ps1) over the fixture logs in
# tests/e2e/fixtures (TEST_PLAN §4.3, §5.7). No game. The fixtures were written to the I10 log formats; each case
# says what it proves.
using module ..\..\scripts\e2e\Verdict.psm1
$ErrorActionPreference = 'Stop'
$fixtures = Join-Path $PSScriptRoot 'fixtures'
$verdictScript = Join-Path $PSScriptRoot '..\..\scripts\e2e\Test-E2eVerdict.ps1'
$failed = [System.Collections.Generic.List[string]]::new()

function Case([string]$Name, [scriptblock]$Body) {
    try { & $Body; Write-Host "ok   $Name" }
    catch { Write-Host "FAIL $Name`n     $($_.Exception.Message)"; $failed.Add($Name) }
}
function Assert([bool]$Condition, [string]$Message) { if (-not $Condition) { throw $Message } }

function Read-Case([string]$Case, [int]$Count = 2) {
    , [E2eInstance[]]@(for ($i = 0; $i -lt $Count; $i++) {
            $inst = ConvertFrom-E2eSidecarLog -Index $i -Lines (Get-Content (Join-Path $fixtures "$Case.i$i.sfxt.log"))
            $xlive = Join-Path $fixtures "$Case.i$i.xlive.log"
            if (Test-Path $xlive) { Add-E2eXliveLog $inst (Get-Content $xlive) }
            $inst
        })
}
function New-Cell([string]$Impair = '', [int]$Battles = 1, [hashtable]$Extra = @{}) {
    $cell = [E2eCell]@{ Scenario = 'fixture'; Name = $Impair; Battles = $Battles; Rules = ConvertFrom-E2eImpair $Impair }
    foreach ($k in $Extra.Keys) { $cell.$k = $Extra[$k] }
    $cell
}
function Hub([string]$Name) { , [E2eBridgeStats[]]@(ConvertFrom-E2eBridgeLog (Get-Content (Join-Path $fixtures "$Name.hub.log")) 'hub') }
function Get-Check($Verdict, [string]$Name) {
    $c = @($Verdict.checks | Where-Object Name -EQ $Name)
    if ($c.Count -ne 1) { throw "check '$Name': $($c.Count) found (have: $(($Verdict.checks | ForEach-Object Name) -join '; '))" }
    $c[0]
}
function Assert-Status($Verdict, [string]$Status) {
    $bad = @($Verdict.checks | Where-Object { -not $_.Ok -and $_.Kind -ne 'info' } | ForEach-Object { "$($_.Name): $($_.Measured)" })
    Assert ($Verdict.status -eq $Status) "status $($Verdict.status), want $Status (not ok: $($bad -join '; '))"
}
# Exactly these gate/validity checks fail: a case must fail for its own reason, not a side effect.
function Assert-Failing($Verdict, [string[]]$Names) {
    $bad = @($Verdict.checks | Where-Object { -not $_.Ok -and $_.Kind -ne 'info' } | ForEach-Object Name | Sort-Object)
    $want = @($Names | Sort-Object)
    Assert (-not (Compare-Object $bad $want)) "failing checks: $($bad -join ', '); want: $($want -join ', ')"
}

$impaired = '*:delay=50,jitter=10,loss=1'

Case 'a clean 2-player GGPO run passes, the hub STATS match the model' {
    $v = Get-E2eVerdict -Cell (New-Cell $impaired) -Instances (Read-Case 'clean') -BridgeStats (Hub 'clean')
    Assert-Status $v 'pass'
    Assert ((Get-Check $v 'i0 battle 1 rollback depth').Limit -like '<= 5 *') 'L 3 + J 1 - d 2 + 2 + loss 1 = 5'
    Assert ((Get-Check $v 'battle 1 finals agree').Measured -eq '0 of 60') 'the 60 shared final frames are compared'
    Assert (Get-Check $v 'hub loss').Ok 'loss 109/10800 is within 1 % +- tolerance'
}

Case 'an unimpaired cell bounds the depth at 2 and asks for no rollbacks' {
    $v = Get-E2eVerdict -Cell (New-Cell '') -Instances (Read-Case 'clean')
    Assert-Failing $v 'i0 battle 1 rollback depth', 'i1 battle 1 rollback depth'
    Assert ((Get-Check $v 'i0 battle 1 rollback depth').Limit -like '<= 2 *') 'max(0, L + J - d) + 2 with L = J = 0'
    Assert (-not @($v.checks | Where-Object Name -Like '*rollbacks exercised')) 'L + J = 0 <= d: no validity check'
}

Case 'a desync fails' {
    $v = Get-E2eVerdict -Cell (New-Cell $impaired) -Instances (Read-Case 'desync') -BridgeStats (Hub 'clean')
    Assert-Status $v 'fail'
    Assert-Failing $v 'i1 desync'
    Assert ((Get-Check $v 'i1 desync').Measured -like '2 (DESYNC: battle 1 frame 340*') 'the DESYNC line and the summary desync count'
}

Case 'a missing "over" fails completion for that instance only' {
    $v = Get-E2eVerdict -Cell (New-Cell $impaired) -Instances (Read-Case 'missing-over') -BridgeStats (Hub 'clean')
    Assert-Status $v 'fail'
    Assert-Failing $v 'i1 completion'
    Assert ((Get-Check $v 'i1 completion').Measured -eq 'over for 0 of 1 (missing 1)') 'names the missing battle'
}

Case 'held frames pass in an expect-held cell and fail in a 0 ms cell' {
    $held = Read-Case 'held'
    $v = Get-E2eVerdict -Cell (New-Cell '*:delay=250,jitter=10,loss=1' -Extra @{ ExpectHeld = $true }) -Instances $held -BridgeStats (Hub 'held')
    Assert-Status $v 'pass'
    Assert ((Get-Check $v 'i0 battle 1 held frames').Kind -eq 'info') 'held frames are expected, not judged'
    Assert ((Get-Check $v 'i0 battle 1 rollback depth').Limit -like '<= 8 *') 'the depth bound caps at 8'
    $v = Get-E2eVerdict -Cell (New-Cell '') -Instances $held
    Assert-Status $v 'fail'
    Assert-Failing $v 'i0 battle 1 held frames', 'i1 battle 1 held frames', 'i0 battle 1 rollback depth', 'i1 battle 1 rollback depth'
}

Case 'an impaired run with 0 rollbacks is invalid, not passed' {
    $v = Get-E2eVerdict -Cell (New-Cell '*:delay=100,jitter=10,loss=3') -Instances (Read-Case 'no-rollbacks') -BridgeStats (Hub 'no-rollbacks')
    Assert-Status $v 'invalid'
    Assert-Failing $v 'i0 rollbacks exercised', 'i1 rollbacks exercised'
    Assert ((Get-Check $v 'i0 rollbacks exercised').Kind -eq 'validity') 'a validity check'
}

Case 'no rollbacks when the measured ping fits the delay is info, not invalid' {
    # Ping up to 112 ms: 56 ms one way, 4 frames. At delay 4 GGPO's input delay covers the link.
    $insts = [E2eInstance[]]@(for ($i = 0; $i -lt 2; $i++) {
            $lines = Get-Content (Join-Path $fixtures "no-rollbacks.i$i.sfxt.log") | ForEach-Object { $_ -replace '^(e2e: battle 1 start: .*) delay 3 ', '$1 delay 4 ' }
            $inst = ConvertFrom-E2eSidecarLog -Index $i -Lines $lines
            Add-E2eXliveLog $inst (Get-Content (Join-Path $fixtures "no-rollbacks.i$i.xlive.log"))
            $inst
        })
    $v = Get-E2eVerdict -Cell (New-Cell '*:delay=100,jitter=10,loss=3') -Instances $insts -BridgeStats (Hub 'no-rollbacks')
    Assert-Status $v 'pass'
    $c = Get-Check $v 'i0 rollbacks exercised'
    Assert ($c.Kind -eq 'info' -and $c.Limit -match 'ping 112 ms d 4') "info with the measured ping: $($c.Kind) $($c.Limit)"
}

Case 'a time-over battle (one round, no KO, a draw) counts as finished' {
    $insts = [E2eInstance[]]@(for ($i = 0; $i -lt 2; $i++) {
            $lines = Get-Content (Join-Path $fixtures "clean.i$i.sfxt.log") | ForEach-Object { $_ -replace '^(e2e: battle 1 over: frames \d+) rounds \d+-\d+ winner -?\d+', '$1 rounds 0-0 winner -1' }
            $inst = ConvertFrom-E2eSidecarLog -Index $i -Lines $lines
            Add-E2eXliveLog $inst (Get-Content (Join-Path $fixtures "clean.i$i.xlive.log"))
            $inst
        })
    $v = Get-E2eVerdict -Cell (New-Cell $impaired) -Instances $insts -BridgeStats (Hub 'clean')
    Assert-Status $v 'pass'
    Assert ((Get-Check $v 'battle 1 same result').Measured -eq 'rounds 0-0 winner -1') 'the draw is the result'
}

Case 'final checksums that differ across logs fail, with no DESYNC line' {
    $v = Get-E2eVerdict -Cell (New-Cell $impaired) -Instances (Read-Case 'finals-mismatch') -BridgeStats (Hub 'clean')
    Assert-Status $v 'fail'
    Assert-Failing $v 'battle 1 finals agree'
    Assert ((Get-Check $v 'battle 1 finals agree').Measured -eq '1 of 60 (first 300)') 'frame 300'
}

Case 'a battle-plan-invalid line fails' {
    $v = Get-E2eVerdict -Cell (New-Cell $impaired) -Instances (Read-Case 'plan-invalid') -BridgeStats (Hub 'clean')
    Assert-Status $v 'fail'
    Assert-Failing $v 'i0 battle 1 battle plan'
}

Case 'ch3 input records during a GGPO battle fail (D21), from xlive''s traffic line' {
    $v = Get-E2eVerdict -Cell (New-Cell $impaired) -Instances (Read-Case 'ch3') -BridgeStats (Hub 'clean')
    Assert-Status $v 'fail'
    Assert-Failing $v 'i0 ch3 inputs (xlive)'
    Assert ((Get-Check $v 'i0 ch3 inputs (xlive)').Measured -like '12 over the run*') (Get-Check $v 'i0 ch3 inputs (xlive)').Measured
    Assert (-not @($v.checks | Where-Object Name -Like '*battle 1 ch3 inputs')) 'no per-battle check: the summary''s ch3_inputs is always -1 (I10)'
}

Case 'one N-way desync is counted once: the seat line is not counted beside its DESYNC: line' {
    $lines = @(
        'e2e: battle 1 start: members 3 machines 0,1,2 spectators - delay 2 netcode ggpo'
        'net: desync with seat 2 at frame 340: mine 21ad9f14, theirs 21ad9f1d'
        'DESYNC: battle 1 frame 340: mine 21ad9f14, theirs 21ad9f1d (12 rollbacks, 0 refused, delay 2)'
    )
    $inst = ConvertFrom-E2eSidecarLog -Index 0 -Lines $lines
    $c = Get-Check (Get-E2eVerdict -Cell (New-Cell '') -Instances @($inst)) 'i0 desync'
    Assert ($c.Measured -like '1 (DESYNC: battle 1 frame 340*') $c.Measured
}

Case 'an online battle on the game''s own netcode fails: every online battle runs on GGPO (an older log)' {
    $native = Read-Case 'native'
    $v = Get-E2eVerdict -Cell (New-Cell '' 2) -Instances $native
    Assert-Status $v 'fail'
    foreach ($i in 0, 1) {
        foreach ($b in 1, 2) { Assert (-not (Get-Check $v "i$i battle $b netcode").Ok) "i$i battle $b is not on GGPO" }
    }
    Assert (-not @($v.checks | Where-Object Name -Like '*native checksums*')) 'the native sums are not read any more'
    Assert ($native[0].SessionStarts -eq 2) 'the host started the session twice (rematch)'
}

Case 'a cancelled battle (no GGPO session) fails, and its reason is shown' {
    $lines = @(
        'net: online battle 1: bslots 1 1 (seat 0, humans 0x3, slots 2)'
        'net: member 1 missing from battle plan'
        'net: battle plan invalid slot 1 has no machine'
        'net: online battle 1 cancelled (a player does not run online rollback): the battle ends for every member, back to the lobby'
        'e2e: battle 1 start: members 2 machines 0,1 spectators - delay 0 netcode ggpo'
        'e2e: battle 1 over: frames 120 rounds 0-0 winner -1'
        'e2e: battle 1 summary {"rollbacks":0,"deepest":0,"replayed":0,"held":0,"refused":0,"finals":0,"desync":-1,"slowest_ms":4.0,"ch3_inputs":-1}'
    )
    $inst = ConvertFrom-E2eSidecarLog -Index 0 -Lines $lines -Seat 0
    Assert ($inst.Battles[1].Cancelled -eq 'a player does not run online rollback') $inst.Battles[1].Cancelled
    $v = Get-E2eVerdict -Cell (New-Cell '') -Instances @($inst)
    Assert-Status $v 'fail'
    $c = Get-Check $v 'i0 battle 1 cancelled'
    Assert (-not $c.Ok -and $c.Measured -eq 'a player does not run online rollback') "$($c.Ok) $($c.Measured)"
}

Case 'a dump or an early exit fails process health' {
    $insts = Read-Case 'clean'
    $insts[1].Dumps = @('SFTK.exe.4242.dmp')
    $insts[0].ExitedEarly = $true; $insts[0].ExitDetail = '(exit 0xc0000005)'
    $v = Get-E2eVerdict -Cell (New-Cell $impaired) -Instances $insts -BridgeStats (Hub 'clean')
    Assert-Failing $v 'i0 process health', 'i1 process health'
}

Case 'an impaired run whose bridge shows no impairment, or no STATS, fails' {
    $v = Get-E2eVerdict -Cell (New-Cell $impaired) -Instances (Read-Case 'clean') -BridgeStats (Hub 'no-shim')
    Assert-Failing $v 'hub delay', 'hub loss'
    $v = Get-E2eVerdict -Cell (New-Cell $impaired) -Instances (Read-Case 'clean')
    Assert-Failing $v 'bridge stats'
}

Case 'per-member bridges: each STATS is judged by the rules of its own seat (asym-150)' {
    function Stats([int]$Seat, [double]$Mean) { [E2eBridgeStats]@{ Sent = 10800; Dropped = 0; DelayedMsMean = $Mean; Source = "i$Seat bridge"; Origin = "$Seat" } }
    function Asym([int]$Members) {
        $rules = [System.Collections.Generic.List[E2eLinkRule]]::new()
        $rules.AddRange([E2eLinkRule[]](ConvertFrom-E2eImpair '*:delay=150' '0'))
        for ($s = 1; $s -lt $Members; $s++) { $rules.AddRange([E2eLinkRule[]](ConvertFrom-E2eImpair '0:delay=150' "$s")) }
        [E2eCell]@{ Scenario = 'fixture'; Name = 'asym-150'; Battles = 1; Rules = $rules.ToArray() }
    }
    # Two members: seat 1's rule to seat 0 covers its whole bridge, so both bridges get the 150 ms band.
    $v = Get-E2eVerdict -Cell (Asym 2) -Instances (Read-Case 'clean') -BridgeStats @((Stats 0 150.4), (Stats 1 149.8))
    Assert ((Get-Check $v 'i0 bridge delay').Ok -and (Get-Check $v 'i1 bridge delay').Ok) 'both bridges in the band'
    $v = Get-E2eVerdict -Cell (Asym 2) -Instances (Read-Case 'clean') -BridgeStats @((Stats 0 150.4), (Stats 1 0.0))
    Assert (-not (Get-Check $v 'i1 bridge delay').Ok) 'an unimpaired seat 1 bridge fails its own band'
    # A missing STATS is named by the seat whose rules it should prove.
    $v = Get-E2eVerdict -Cell (Asym 2) -Instances (Read-Case 'clean') -BridgeStats @(Stats 0 150.4)
    Assert (-not (Get-Check $v 'seat 1 bridge stats').Ok) 'seat 1 without STATS fails'
    # Three members: seat 1's STATS also count its unimpaired link to seat 2, so it has no band; seat 0 still has one.
    $v = Get-E2eVerdict -Cell (Asym 3) -Instances (Read-Case 'drop' 3) -BridgeStats @((Stats 0 150.4), (Stats 1 75.0), (Stats 2 75.0))
    Assert ((Get-Check $v 'i0 bridge delay').Ok) 'seat 0 in the band'
    $c = Get-Check $v 'i1 bridge stats'
    Assert ($c.Kind -eq 'info' -and $c.Ok) "seat 1 is info only: $($c.Kind) $($c.Limit)"
}

Case 'the hub''s STATS for a rule to one seat are info even with two members (hub-1way-100)' {
    # The hub counts what goes to seat 0 (undelayed) with what goes to seat 1: its mean is no band for '1:delay=100'.
    $stats = [E2eBridgeStats]@{ Sent = 10800; Dropped = 0; DelayedMsMean = 50.1; Source = 'hub'; Origin = '*' }
    $v = Get-E2eVerdict -Cell (New-Cell '1:delay=100') -Instances (Read-Case 'clean') -BridgeStats @($stats)
    $c = Get-Check $v 'hub stats'
    Assert ($c.Kind -eq 'info' -and $c.Ok) "the hub is info only: $($c.Kind) $($c.Limit)"
}

Case 'a spectator is not asked for rollbacks, a fighter with late inputs is (hub-1way-100, testpc-4)' {
    $insts = Read-Case 'clean'
    # Seat 1 watches battle 1 here: GGPO's spectator plays confirmed frames, so a delay to it causes no rollback.
    foreach ($b in $insts[1].Battles.Values) { $b.Spectators = @(1) }
    $v = Get-E2eVerdict -Cell (New-Cell '1:delay=100') -Instances $insts
    Assert (-not @($v.checks | Where-Object Name -EQ 'i1 rollbacks exercised')) 'no rollback check for the spectator'
    $v = Get-E2eVerdict -Cell (New-Cell '1:delay=100') -Instances (Read-Case 'clean')
    Assert (@($v.checks | Where-Object Name -EQ 'i1 rollbacks exercised').Count -eq 1) 'the fighter whose inputs come late is checked'
    Assert (-not @($v.checks | Where-Object Name -EQ 'i0 rollbacks exercised')) 'seat 0 receives nothing late: no check'
}

Case 'impairment rules: I7 parsed, bad rules refused' {
    $r = ConvertFrom-E2eImpair '0:delay=150,class=ggpo; *:loss=2,outage=5000+1500' '1'
    Assert ($r.Count -eq 2 -and $r[0].Target -eq '0' -and $r[0].Class -eq 'ggpo' -and $r[1].Outage -and $r[1].Origin -eq '1') 'two rules'
    foreach ($bad in 'delay=5', '*:speed=3', '*:class=quic', '*:outage=5000') {
        $threw = $false
        try { [void](ConvertFrom-E2eImpair $bad) } catch { $threw = $true }
        Assert $threw "'$bad' must be refused"
    }
}

Case 'impairment rules: the I7 golden file''s parse and reject lists, as the bridge takes them' {
    $golden = Get-Content -Raw (Join-Path $PSScriptRoot '..\data\impair-golden.json') | ConvertFrom-Json
    foreach ($p in $golden.parse) {
        try { [void](ConvertFrom-E2eImpair $p.cfg) } catch { throw "'$($p.cfg)' must parse: $($_.Exception.Message)" }
    }
    foreach ($bad in $golden.reject) {
        $threw = $false
        try { [void](ConvertFrom-E2eImpair $bad) } catch { $threw = $true }
        Assert $threw "'$bad' must be refused"
    }
}

# A GGPO battle as the M3 sidecar logs it (run 20261109-0841-m3-2pc-r2): sums only in the Fight scenes, here two
# rounds, Fight [0, 1931) and [2718, 6514) of 8181 frames, sent as "net: final sum <key> <frame> <checksum>"; the
# summary's ch3_inputs -1 (xlive counts them). -Skip drops the finals of those frames, -Scenes 0 logs no scene line.
function New-M3Log([int[]]$Skip = @(), [bool]$Scenes = $true, [string]$Key = '0.1', [string[]]$Extra = @()) {
    $fights = @(@(0, 1930), @(2718, 6513))
    @(
        'online: seat 0 gen 1 ina 0.0.1.1'
        'e2e: battle 1 start: members 2 machines 0,1 spectators - delay 2 netcode ggpo'
        if ($Scenes) {
            'scene: frame 0 -> .?AVFight@Main@Flow@Battle@SFTK@XG@@ (13FB8420, pending 0, request t)'
            'scene: frame 1931 -> .?AVFinish@Main@Flow@Battle@SFTK@XG@@ (17C46E50, pending 0, request sh)'
            'scene: frame 2265 -> .?AVRoundResultDemo@Main@Flow@Battle@SFTK@XG@@ (17C46B70, pending 0, request dResultDemo)'
            'scene: frame 2718 -> .?AVFight@Main@Flow@Battle@SFTK@XG@@ (13FB8420, pending 0, request t)'
        }
        foreach ($f in $fights) {
            for ($n = [int][math]::Ceiling($f[0] / 10) * 10; $n -le $f[1]; $n += 10) { if ($n -notin $Skip) { 'net: final sum {0} {1} {2:x8} (40 rollbacks)' -f $Key, $n, ($n * 2654435761 % 4294967296) } }
        }
        if ($Scenes) { 'scene: frame 6514 -> .?AVFinish@Main@Flow@Battle@SFTK@XG@@ (17C46E50, pending 0, request sh)' }
        $Extra
        'e2e: battle 1 over: frames 8181 rounds 2-0 winner 0'
        'e2e: battle 1 summary {"rollbacks":40,"deepest":2,"replayed":120,"held":0,"refused":0,"finals":574,"desync":-1,"slowest_ms":14.8,"ch3_inputs":-1}'
    )
}
function Read-M3([string[][]]$Logs, [string[]]$Xlive = @('[9000] xlive: traffic tcp_tx 12000 tcp_rx 11000 vdp_tx 400 vdp_rx 380 ch3_inputs 0')) {
    , [E2eInstance[]]@(for ($i = 0; $i -lt $Logs.Count; $i++) {
            $inst = ConvertFrom-E2eSidecarLog -Index $i -Lines $Logs[$i]
            $inst.Seat = $i
            Add-E2eXliveLog $inst $Xlive
            $inst
        })
}

Case 'the M3 sidecar''s "net: final sum <key> <frame> <checksum>" lines are its finals, compared across instances' {
    $insts = Read-M3 @((New-M3Log), (New-M3Log))
    Assert ($insts[0].Battles[1].Finals.Count -eq 574 -and $insts[0].Battles[1].Finals[2720] -eq ('{0:x8}' -f (2720 * 2654435761 % 4294967296))) "finals $($insts[0].Battles[1].Finals.Count)"
    $v = Get-E2eVerdict -Cell (New-Cell '') -Instances $insts
    Assert-Status $v 'pass'
    Assert ((Get-Check $v 'battle 1 finals agree').Measured -eq '0 of 574') (Get-Check $v 'battle 1 finals agree').Measured
    Assert ((Get-Check $v 'battle 1 sum key').Measured -eq '0.1') 'both name battle 0.1'
    # One differing sum fails, as with the older line.
    $other = New-M3Log
    $other[10] = $other[10] -replace ' [0-9a-f]{8} \(', ' deadbeef ('
    $v = Get-E2eVerdict -Cell (New-Cell '') -Instances (Read-M3 @((New-M3Log), $other))
    Assert-Failing $v 'battle 1 finals agree'
    # The same battle number on two keys: the instances counted different battles.
    $v = Get-E2eVerdict -Cell (New-Cell '') -Instances (Read-M3 @((New-M3Log), (New-M3Log -Key '0.2')))
    Assert-Failing $v 'battle 1 sum key'
    # The older "net: final frame" line still parses (no key).
    $old = ConvertFrom-E2eSidecarLog -Index 0 -Lines @('e2e: battle 1 start: members 2 machines 0,1 spectators - delay 2 netcode ggpo', 'net: final frame 10 checksum 2E2AC0EA (4 rollbacks)')
    Assert ($old.Battles[1].Finals[10] -eq '2e2ac0ea' -and -not $old.Battles[1].SumKeys.Count) 'legacy final frame'
}

Case 'finals coverage counts the Fight frames the sums are taken in, not the whole battle' {
    # 574 sums over 8181 frames is 70 % of frames/10, all of the Fight frames/10.
    $v = Get-E2eVerdict -Cell (New-Cell '') -Instances (Read-M3 @((New-M3Log), (New-M3Log)))
    $c = Get-Check $v 'i0 battle 1 finals coverage'
    Assert ($c.Ok -and $c.Measured -eq '100.0 % (574 of 574 Fight frames/10)') $c.Measured
    # A peer that lost the sums of 40 Fight frames/10 (7 %) fails, the other passes.
    $skip = @(for ($n = 3000; $n -lt 3400; $n += 10) { $n })
    $v = Get-E2eVerdict -Cell (New-Cell '') -Instances (Read-M3 @((New-M3Log), (New-M3Log -Skip $skip)))
    Assert-Failing $v 'i1 battle 1 finals coverage'
    Assert ((Get-Check $v 'i1 battle 1 finals coverage').Measured -like '93.0 % (534 of 574 Fight frames/10)') (Get-Check $v 'i1 battle 1 finals coverage').Measured
    # Without scene lines every 10th frame of the battle counts, as before.
    $v = Get-E2eVerdict -Cell (New-Cell '') -Instances (Read-M3 @((New-M3Log -Scenes $false), (New-M3Log -Scenes $false)))
    Assert ((Get-Check $v 'i0 battle 1 finals coverage').Measured -like '*(574 of 818 frames/10, no scene lines)') (Get-Check $v 'i0 battle 1 finals coverage').Measured
    # A Fight scene with no sum at all fails too.
    $none = @(New-M3Log | Where-Object { $_ -notlike 'net: final sum*' })
    $v = Get-E2eVerdict -Cell (New-Cell '') -Instances (Read-M3 @($none, $none))
    Assert (-not (Get-Check $v 'i0 battle 1 finals coverage').Ok) 'no finals'
}

Case 'a GGPO battle with nothing to cover is info when a drop cut it, a failure in a clean cell' {
    # OnlineBattle Close logs start, over and summary for every online battle, also one whose GGPO session never
    # opened: frames 0, no scene line, no sum.
    $empty = @(
        'online: seat 0 gen 1 ina 0.0.1.1'
        'e2e: battle 1 start: members 2 machines 0,1 spectators - delay 2 netcode ggpo'
        'e2e: battle 1 over: frames 0 rounds 0-0 winner -1'
        'e2e: battle 1 summary {"rollbacks":0,"deepest":0,"replayed":0,"held":0,"refused":0,"finals":0,"desync":-1,"slowest_ms":0,"ch3_inputs":-1}'
    )
    $drop = New-Cell '' 1 @{ DropInstance = 1; DropBattle = 1; DropLobby = $true }
    $c = Get-Check (Get-E2eVerdict -Cell $drop -Instances (Read-M3 @(, $empty))) 'i0 battle 1 finals coverage'
    Assert ($c.Kind -eq 'info' -and $c.Measured -like 'no frames/10, no scene lines (0 finals), battle cut by a drop') "$($c.Kind) $($c.Measured)"
    $c = Get-Check (Get-E2eVerdict -Cell (New-Cell '') -Instances (Read-M3 @(, $empty))) 'i0 battle 1 finals coverage'
    Assert ($c.Kind -eq 'gate' -and -not $c.Ok -and $c.Measured -eq 'no frames/10, no scene lines (0 finals)') "$($c.Kind) $($c.Ok) $($c.Measured)"
}

Case 'scene lines after a rollback replace the later ones (the resimulation passes the KO again)' {
    $b = [E2eBattle]@{ Number = 1 }
    $b.AddScene(0, $true)
    $b.AddScene(1931, $false)    # predicted KO at 1931
    $b.AddScene(1925, $true)     # rolled back to 1924: Fight again from 1925
    $b.AddScene(1940, $false)    # the corrected KO at 1940
    Assert ($b.SumFramesWanted(3000) -eq 194) "0..1930 in Fight: $($b.SumFramesWanted(3000))"
    Assert ($b.SumFramesWanted(1000) -eq 101) 'up to the last frame only'
    $b2 = [E2eBattle]@{ Number = 1 }
    Assert ($b2.SumFramesWanted(3000) -eq -1) 'no scene line: unknown'
}

Case 'ch3 records (D21): the summary''s -1 hands the count to xlive''s traffic lines' {
    $line = { param($n) "[19000] xlive: traffic tcp_tx 12000 tcp_rx 11000 vdp_tx 400 vdp_rx 380 ch3_inputs $n" }
    # Zero over the run passes, with no per-battle check on the -1.
    $v = Get-E2eVerdict -Cell (New-Cell '') -Instances (Read-M3 @((New-M3Log), (New-M3Log)) @((& $line 0), (& $line 0)))
    Assert-Status $v 'pass'
    Assert (-not @($v.checks | Where-Object Name -EQ 'i0 battle 1 ch3 inputs')) 'no check on the summary''s -1'
    Assert ((Get-Check $v 'i0 ch3 inputs (xlive)').Measured -eq '0 over the run (2 traffic lines)') (Get-Check $v 'i0 ch3 inputs (xlive)').Measured
    # Records sent: the last (highest) count fails it.
    $v = Get-E2eVerdict -Cell (New-Cell '') -Instances (Read-M3 @((New-M3Log), (New-M3Log)) @((& $line 0), (& $line 900)))
    Assert-Failing $v 'i0 ch3 inputs (xlive)', 'i1 ch3 inputs (xlive)'
    Assert ((Get-Check $v 'i0 ch3 inputs (xlive)').Measured -like '900 over the run*') (Get-Check $v 'i0 ch3 inputs (xlive)').Measured
    # No traffic line: D21 was not measured.
    $v = Get-E2eVerdict -Cell (New-Cell '') -Instances (Read-M3 @((New-M3Log), (New-M3Log)) @())
    Assert-Status $v 'invalid'
    Assert-Failing $v 'i0 ch3 inputs (xlive)', 'i1 ch3 inputs (xlive)'
    # No battle is excused: a battle logged on another netcode (an older sidecar) fails, and the count still counts.
    $mixed = @(New-M3Log) + @('e2e: battle 2 start: members 2 machines 0,1 spectators - delay 1 netcode native', 'e2e: battle 2 over: frames 600 rounds 2-0 winner 0')
    $v = Get-E2eVerdict -Cell (New-Cell '' 2) -Instances (Read-M3 @($mixed, $mixed) @((& $line 900)))
    $c = Get-Check $v 'i0 ch3 inputs (xlive)'
    Assert ($c.Kind -eq 'gate' -and -not $c.Ok -and $c.Measured -like '900 over the run*') "$($c.Kind) $($c.Measured)"
    Assert (-not (Get-Check $v 'i0 battle 2 netcode').Ok) 'battle 2 is not on GGPO'
}

# The whole path a run takes: plan.json + results.json + the instances' logs in a run folder, judged by the script.
function New-DropRun([string]$Dir, [int]$Mark) {
    New-Item -ItemType Directory -Force $Dir | Out-Null
    $plan = [ordered]@{
        scenario = 'drop-mid-battle'; cell = 'clean'; battles = 1; expectHeld = $false
        drop = @{ instance = 2; battle = 1; lobby = $true }; impair = @()
        instances = @(0, 1, 2 | ForEach-Object { [ordered]@{ index = $_; seat = $_ } })
    }
    $plan | ConvertTo-Json -Depth 5 | Set-Content (Join-Path $Dir 'plan.json')
    $results = [ordered]@{
        instances = @(0, 1, 2 | ForEach-Object {
                [ordered]@{ index = $_; dropped = ($_ -eq 2); exitedEarly = $false; dropXliveMark = $(if ($_ -eq 2) { -1 } else { $Mark }); dumps = @() }
            })
    }
    $results | ConvertTo-Json -Depth 5 | Set-Content (Join-Path $Dir 'results.json')
    foreach ($i in 0, 1, 2) {
        $data = Join-Path $Dir "i$i\data"
        New-Item -ItemType Directory -Force $data | Out-Null
        Copy-Item (Join-Path $fixtures "drop.i$i.sfxt.log") (Join-Path $data 'sfxt.log')
        Copy-Item (Join-Path $fixtures "drop.i$i.xlive.log") (Join-Path $data 'xlive.log')
    }
}

Case 'drop mid battle: the others see the disconnect and go back to the lobby (Test-E2eVerdict.ps1)' {
    $tmp = Join-Path ([IO.Path]::GetTempPath()) "sfxt-verdict-$PID"
    try {
        # The drop happened after line 7 of the survivors' xlive.log (the link down and XSessionModify come after it).
        New-DropRun (Join-Path $tmp 'ok') 7
        $out = & pwsh -NoProfile -File $verdictScript -Run (Join-Path $tmp 'ok')
        Assert ($LASTEXITCODE -eq 0) "exit $LASTEXITCODE`n$($out -join "`n")"
        $json = Get-Content (Join-Path $tmp 'ok\verdict.json') -Raw | ConvertFrom-Json
        Assert ($json.passed -and $json.status -eq 'pass') 'verdict.json says pass'
        Assert (@($json.checks | Where-Object name -EQ 'i1 back to the lobby after the drop').Count -eq 1) 'the lobby check ran'
        # Marked after the survivors' last XSessionModify: they never got back to the lobby.
        New-DropRun (Join-Path $tmp 'stuck') 99
        $out = & pwsh -NoProfile -File $verdictScript -Run (Join-Path $tmp 'stuck')
        Assert ($LASTEXITCODE -eq 1) "exit $LASTEXITCODE, want 1`n$($out -join "`n")"
    } finally {
        Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
    }
}

Case 'a bridge run: each member''s STATS line is read from its own bridge.log (Test-E2eVerdict.ps1, loss-2)' {
    $tmp = Join-Path ([IO.Path]::GetTempPath()) "sfxt-verdict-stats-$PID"
    try {
        [ordered]@{
            scenario = 'm3-2pc-imp'; cell = 'loss-2'; battles = 1; expectHeld = $false
            impair = @(@{ origin = '0'; config = '*:loss=2' }, @{ origin = '1'; config = '*:loss=2' })
            instances = @(0, 1 | ForEach-Object { [ordered]@{ index = $_; seat = $_ } })
        } | ConvertTo-Json -Depth 5 | Set-Content (Join-Path (New-Item -ItemType Directory -Force $tmp) 'plan.json')
        foreach ($i in 0, 1) {
            $data = New-Item -ItemType Directory -Force (Join-Path $tmp "i$i\data")
            Set-Content (Join-Path $data 'sfxt.log') (New-M3Log)
            Set-Content (Join-Path $data 'xlive.log') '[9000] xlive: traffic tcp_tx 12000 tcp_rx 11000 vdp_tx 400 vdp_rx 380 ch3_inputs 0'
            # As the sidecar tees it: the bridge's output, STATS last (Stop-E2eBridge.ps1 made it leave).
            Set-Content (Join-Path $data 'bridge.log') @('LINK 17000', 'MEMBER 1 up E2E-1', "STATS sent 20000 dropped $(400 + 10 * $i) delayed_ms_mean 0.0")
        }
        $out = & pwsh -NoProfile -File $verdictScript -Run $tmp
        Assert ($LASTEXITCODE -eq 0) "exit $LASTEXITCODE`n$($out -join "`n")"
        $json = Get-Content (Join-Path $tmp 'verdict.json') -Raw | ConvertFrom-Json
        foreach ($name in 'i0 bridge loss', 'i1 bridge loss', 'i0 bridge delay', 'i1 bridge delay') {
            Assert (@($json.checks | Where-Object { $_.name -eq $name -and $_.ok }).Count -eq 1) "$name passes"
        }
        # A bridge that was killed before it could print (the run before Stop-E2eBridge.ps1): that seat fails.
        Set-Content (Join-Path $tmp 'i1\data\bridge.log') @('LINK 17100')
        $out = & pwsh -NoProfile -File $verdictScript -Run $tmp
        Assert ($LASTEXITCODE -eq 1) "exit $LASTEXITCODE, want 1`n$($out -join "`n")"
        Assert ([bool]@($out -like 'FAIL seat 1 bridge stats: no STATS line*').Count) ($out -join "`n")
    } finally {
        Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
    }
}

if ($failed.Count) { Write-Host "verdict tests: $($failed.Count) failed: $($failed -join '; ')"; exit 1 }
Write-Host 'verdict tests: all passed'
exit 0
