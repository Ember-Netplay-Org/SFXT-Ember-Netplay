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

Case 'ch3 input records during a GGPO battle fail (D21)' {
    $v = Get-E2eVerdict -Cell (New-Cell $impaired) -Instances (Read-Case 'ch3') -BridgeStats (Hub 'clean')
    Assert-Status $v 'fail'
    Assert-Failing $v 'i0 battle 1 ch3 inputs'
}

Case 'native netcode: two battles pass; differing native checksums are informational until U13' {
    $native = Read-Case 'native'
    $v = Get-E2eVerdict -Cell (New-Cell '' 2) -Instances $native
    Assert-Status $v 'pass'
    Assert (-not @($v.checks | Where-Object Name -Like '*ch3 inputs')) 'ch3 records are the native netcode itself'
    Assert ((Get-Check $v 'battle 2 native checksums agree').Measured -eq '0 of 60') '3 rounds x 20 frames'
    Assert ($native[0].SessionStarts -eq 2) 'the host started the session twice (rematch)'
    $native[1].Battles[2].NativeSums['2/100'] = 'deadbeef'
    $v = Get-E2eVerdict -Cell (New-Cell '' 2) -Instances $native
    Assert-Status $v 'pass'
    Assert (-not (Get-Check $v 'battle 2 native checksums agree').Ok) 'the difference is reported'
    $v = Get-E2eVerdict -Cell (New-Cell '' 2 @{ NativeSumsRequired = $true }) -Instances $native
    Assert-Failing $v 'battle 2 native checksums agree'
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

# The whole path a run takes: plan.json + results.json + the instances' logs in a run folder, judged by the script.
function New-DropRun([string]$Dir, [int]$Mark) {
    New-Item -ItemType Directory -Force $Dir | Out-Null
    $plan = [ordered]@{
        scenario = 'drop-mid-battle-ggpo'; cell = 'clean'; battles = 1; expectHeld = $false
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

if ($failed.Count) { Write-Host "verdict tests: $($failed.Count) failed: $($failed -join '; ')"; exit 1 }
Write-Host 'verdict tests: all passed'
exit 0
