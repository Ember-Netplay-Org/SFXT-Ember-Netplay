param(
	[Parameter(Mandatory)][string]$Mine,
	[Parameter(Mandatory)][string]$Theirs,
	[int]$MaxRuns = 12 # differing byte runs shown per object
)
# Compares the two peers' sfxt.log (or their desync reports from Bugsink: each peer sends its own, tagged
# desync_battle and desync_frame, whose "desync" extra is its DESYNC block; save each event's JSON to a file) at the
# battle frame whose checksums first differed (Sidecar.cxx Desync): the inputs each side simulated before it,
# then each object's gameplay state, byte by byte.
#   scripts\desync-diff.ps1 -Mine host-sfxt.log -Theirs guest-sfxt.log
#   scripts\desync-diff.ps1 -Mine host-event.json -Theirs guest-event.json
# Same inputs with different state: the sim is not deterministic there. Different inputs: GGPO's side.
$ErrorActionPreference = 'Stop'

# A log's lines, or a report event's (JSON): its "desync" extra, else its "log" extra.
function Read-Lines([string]$path) {
	$full = (Resolve-Path $path).Path
	$text = [System.IO.File]::ReadAllText($full)
	if ($text.TrimStart().StartsWith('{')) {
		$event = $text | ConvertFrom-Json
		$extra = if ($event.PSObject.Properties['extra']) { $event.extra } elseif ($event.PSObject.Properties['data']) { $event.data.extra } else { $null }
		$body = if ($extra -and $extra.PSObject.Properties['desync']) { $extra.desync } elseif ($extra -and $extra.PSObject.Properties['log']) { $extra.log } else { throw "$path is JSON but has no extra.desync or extra.log" }
		return $body -split "`r?`n"
	}
	[System.IO.File]::ReadLines($full)
}

function Read-Desync([string]$path) {
	$desync = $null; $inputs = @{}; $states = [System.Collections.Generic.List[object]]::new()
	foreach ($line in (Read-Lines $path)) {
		if ($line -match '^DESYNC: battle (\d+) frame (\d+): mine ([0-9a-f]+), theirs ([0-9a-f]+)(.*)$') {
			if ($desync) { break } # the first desync of the log only
			$desync = [pscustomobject]@{ Battle = [int]$Matches[1]; Frame = [int]$Matches[2]; Sum = $Matches[3]; Rest = $Matches[5] }
		} elseif ($desync -and $line -match '^desync: inputs frame (\d+): ([0-9a-f]+) ([0-9a-f]+)$') {
			$inputs[[int]$Matches[1]] = "$($Matches[2]) $($Matches[3])"
		} elseif ($desync -and $line -match '^desync: state (\S+) ([0-9a-f]*)$') {
			$states.Add([pscustomobject]@{ Class = $Matches[1]; Hex = $Matches[2] })
		}
	}
	if (-not $desync) { throw "$path has no DESYNC line" }
	[pscustomobject]@{ Desync = $desync; Inputs = $inputs; States = $states }
}

$a = Read-Desync $Mine
$b = Read-Desync $Theirs
"mine:   battle $($a.Desync.Battle) frame $($a.Desync.Frame) checksum $($a.Desync.Sum)$($a.Desync.Rest)"
"theirs: battle $($b.Desync.Battle) frame $($b.Desync.Frame) checksum $($b.Desync.Sum)$($b.Desync.Rest)"
if ($a.Desync.Frame -ne $b.Desync.Frame) { "The two logs name different frames: the later one compared a frame the earlier one had already passed." }

''
'== inputs (P1 P2) before the frame'
$sameInputs = $true
foreach ($f in (@($a.Inputs.Keys) + @($b.Inputs.Keys) | Sort-Object -Unique)) {
	$x = $a.Inputs[$f]; $y = $b.Inputs[$f]
	if ($x -ne $y) { $sameInputs = $false; "  frame ${f}: mine $x, theirs $y" }
}
if ($sameInputs) { '  identical: both sides simulated the same inputs' }

''
'== state'
if ($a.States.Count -ne $b.States.Count) { "  object count differs: mine $($a.States.Count), theirs $($b.States.Count)" }
$differ = 0
for ($i = 0; $i -lt [Math]::Min($a.States.Count, $b.States.Count); $i++) {
	$x = $a.States[$i]; $y = $b.States[$i]
	if ($x.Class -ne $y.Class) { "  object $i is $($x.Class) here and $($y.Class) there: the walks differ from here"; break }
	if ($x.Hex -eq $y.Hex) { continue }
	$differ++
	$bytes = [Math]::Min($x.Hex.Length, $y.Hex.Length) / 2
	$runs = [System.Collections.Generic.List[string]]::new(); $start = -1
	for ($o = 0; $o -le $bytes; $o++) {
		$same = $o -eq $bytes -or $x.Hex.Substring($o * 2, 2) -eq $y.Hex.Substring($o * 2, 2)
		if (-not $same -and $start -lt 0) { $start = $o }
		if ($same -and $start -ge 0) {
			$n = [Math]::Min($o - $start, 16)
			$runs.Add(('+0x{0:x}..+0x{1:x}: {2} vs {3}' -f $start, ($o - 1), $x.Hex.Substring($start * 2, $n * 2), $y.Hex.Substring($start * 2, $n * 2)))
			$start = -1
		}
	}
	"  $($x.Class) (object $i, $bytes bytes$(if ($x.Hex.Length -ne $y.Hex.Length) { ", sizes differ" })): $($runs.Count) runs"
	$runs | Select-Object -First $MaxRuns | ForEach-Object { "    $_" }
}
"  $differ of $($a.States.Count) objects differ"
