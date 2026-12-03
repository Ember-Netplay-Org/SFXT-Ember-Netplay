# What each netplay battle's sounds did, from a sidecar log written with SFXT_SOUND_LOG=1: of the sounds of the final
# frames (what the match really was, after every rollback), which were heard and how far off their frame; which real
# sounds were heard for something a rollback took back; and which stopped playing well before their cue's length.
param(
    [Parameter(Mandatory)][string]$Log,
    [switch]$List   # every sound never heard, off its frame, taken back or cut short, one per line
)

function New-Battle {
    @{
        Final    = @{}   # frame -> the stubs its last pass played
        RealInFrame = ''   # the battle's by-handle calls with a real handle inside a frame
        Follows  = [System.Collections.Generic.List[object]]::new()
        RealEnd  = @{}   # real handle -> the frames it played
        LengthMs = @{}   # "sheet/cue" -> ms
        Restores = 0
    }
}

function Write-Battle($battle, [int]$number) {
    $stubs = @($battle.Final.Values | ForEach-Object { $_ } | Sort-Object Frame)
    $nameOf = { param($s) "$($s.Stub)/$($s.Frame)/$($s.Cat)/$($s.A)/$($s.B)" }
    $isFinal = @{}
    foreach ($stub in $stubs) { $isFinal[(& $nameOf $stub)] = $true }
    $firstFollow = @{}
    $lastOfReal = @{}
    foreach ($follow in $battle.Follows) {
        $name = & $nameOf $follow
        if (-not $firstFollow.ContainsKey($name)) { $firstFollow[$name] = $follow }
        $lastOfReal[$follow.Real] = $follow
    }

    $never = [System.Collections.Generic.List[object]]::new()
    $off = [System.Collections.Generic.List[object]]::new()
    $onFrame = 0
    foreach ($stub in $stubs) {
        $follow = $firstFollow[(& $nameOf $stub)]
        if (-not $follow) { $never.Add([pscustomobject]@{ Frame = $stub.Frame; Cat = $stub.Cat; A = $stub.A; B = $stub.B; Ms = $battle.LengthMs["$($stub.A)/$($stub.B)"] }); continue }
        $offset = $follow.Started - $stub.Frame
        if ($offset -eq 0) { $onFrame++ } else { $off.Add([pscustomobject]@{ Frame = $stub.Frame; Cat = $stub.Cat; A = $stub.A; B = $stub.B; Offset = $offset }) }
    }
    $phantom = [System.Collections.Generic.List[object]]::new()
    $short = [System.Collections.Generic.List[object]]::new()
    foreach ($real in $lastOfReal.Keys) {
        $follow = $lastOfReal[$real]
        $played = $battle.RealEnd[$real]
        if (-not $isFinal.ContainsKey((& $nameOf $follow))) {
            $phantom.Add([pscustomobject]@{ Frame = $follow.Frame; Cat = $follow.Cat; A = $follow.A; B = $follow.B; Heard = $played })
            continue
        }
        $ms = $battle.LengthMs["$($follow.A)/$($follow.B)"]
        if ($null -ne $played -and $ms -and $played * 1000 / 60 -lt $ms * 0.6) {
            $short.Add([pscustomobject]@{ Frame = $follow.Frame; Cat = $follow.Cat; A = $follow.A; B = $follow.B; Heard = $played; Of = [int]($ms * 60 / 1000) })
        }
    }

    "battle ${number}: $($stubs.Count) sounds in the final frames ($($battle.Restores) rollbacks): $onFrame started on their frame, $($off.Count) off it, $($never.Count) never heard"
    "  $($phantom.Count) real sounds for something a rollback took back; $($short.Count) stopped playing before 60 % of their cue's length"
    if ($battle.RealInFrame) { "  by-handle calls with a real handle inside a frame: $($battle.RealInFrame)" }
    if ($off.Count) {
        '  offset in frames (+ late, - early: a taken-back sound of the same kind played on): ' +
            (($off | Group-Object Offset | Sort-Object { [int]$_.Name } | ForEach-Object { "$($_.Name) x$($_.Count)" }) -join ', ')
    }
    foreach ($set in @(@{ Name = 'never heard'; Rows = $never }, @{ Name = 'taken back'; Rows = $phantom }, @{ Name = 'off their frame'; Rows = $off }, @{ Name = 'cut short'; Rows = $short })) {
        if (-not $set.Rows.Count) { continue }
        "  $($set.Name), by category: " + (($set.Rows | Group-Object Cat | Sort-Object { [int]$_.Name } | ForEach-Object { "cat $($_.Name) x$($_.Count)" }) -join ', ')
        if ($List) { $set.Rows | Sort-Object Frame | Format-Table -AutoSize | Out-String -Width 200 }
    }
}

$battle = New-Battle
$number = 0
foreach ($line in [System.IO.File]::ReadLines($Log)) {
    if (-not $line.StartsWith('sound: ')) { continue }
    if ($line -eq 'sound: battle') {
        if ($battle.Final.Count) { Write-Battle $battle (++$number) }
        $battle = New-Battle
    } elseif ($line -match '^sound: netplay over: (\d+) by-handle') {
        $battle.RealInFrame = $Matches[1]
    } elseif ($line -match '^sound: restore frame (\d+)') {
        $battle.Restores++
        $from = [int]$Matches[1]
        foreach ($frame in @($battle.Final.Keys)) { if ($frame -ge $from) { $battle.Final.Remove($frame) } }
    } elseif ($line -match '^sound: length sheet (-?\d+) cue (-?\d+): (\d+) ms') {
        $battle.LengthMs["$($Matches[1])/$($Matches[2])"] = [int]$Matches[3]
    } elseif ($line -match '^sound: play stub(?:-resim)? actor \S+ cat (\d+) a (-?\d+) b (-?\d+) cue (-?\d+) e (-?\d+) -> (\w+) frame (\d+)') {
        $frame = [int]$Matches[7]
        if (-not $battle.Final.ContainsKey($frame)) { $battle.Final[$frame] = [System.Collections.Generic.List[object]]::new() }
        $battle.Final[$frame].Add([pscustomobject]@{ Frame = $frame; Stub = $Matches[6]; Cat = [int]$Matches[1]; A = $Matches[2]; B = $Matches[3] })
    } elseif ($line -match '^sound: real (\w+) follows stub (\w+) of frame (\d+) \(cat (\d+) a (-?\d+) b (-?\d+)\), started at frame (\d+)') {
        $battle.Follows.Add([pscustomobject]@{ Real = $Matches[1]; Stub = $Matches[2]; Frame = [int]$Matches[3]; Cat = [int]$Matches[4]; A = $Matches[5]; B = $Matches[6]
                Started = [int]$Matches[7] })
    } elseif ($line -match '^sound: real (\w+) (?:stopped playing|let go) after (\d+) frames') {
        $battle.RealEnd[$Matches[1]] = [int]$Matches[2]
    }
}
if ($battle.Final.Count) { Write-Battle $battle (++$number) }
if (-not $number) { 'no netplay battle with sound lines in this log (SFXT_SOUND_LOG=1?)' }
