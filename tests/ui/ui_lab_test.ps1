# SfxtUiLabShots (label ui): the room's lab walks every scripted step (--walk) and then draws every state (--shot) at
# 1280x720. Passes when the lab exits 0, every walk step is PASS (and every step this test names is there), and the
# pictures are exactly the expected states.
#   ui_lab_test.ps1 -Lab <SfxtUiLab.exe> -Out <folder>
param(
    [Parameter(Mandatory)][string]$Lab,
    [Parameter(Mandatory)][string]$Out
)
$ErrorActionPreference = 'Stop'

# The lab's States, in order (src/sfxt/lab/SfxtUiLab.cxx): the room's on its model (ROOM), the legacy forced room's, then
# the native room's (UI1).
$states = 'home', 'home-closed', 'joining', 'host-alone', 'lobby', 'lobby-line', 'ready', 'playing', 'watching', 'result',
    'pairs-lobby', 'pairs-playing', 'picker', 'picker-pairs', 'rules', 'browse', 'legacy-forced',
    'online-home', 'online-joining', 'online-host-2', 'online-guest-3', 'online-host-4'
# Every room action the walk must reach: the room's, then the native room's.
$actions = 'table-ready', 'picker-done', 'start-starts', 'start-event', 'match-over', 'mode-2v2', 'rounds-5', 'timer-none',
    'stage-wraps', 'delay-shared', 'rotation-loser', 'firstto-2', 'public-effect', 'role-watch', 'role-back', 'delay-right',
    'copy-copies', 'leave-leaves', 'join-pastes', 'guest-ready', 'guest-leaves', 'browse-lists', 'room-joins', 'room-back-closes',
    'online-browse-lists', 'online-room-joins', 'online-copy-copies', 'online-leave-leaves', 'online-join-pastes',
    'online-host-hosts', 'online-public-on', 'online-public-off', 'online-back-closes', 'online-continue-closes'

if (Test-Path $Out) { Remove-Item -Recurse -Force $Out }
New-Item -ItemType Directory -Force $Out | Out-Null
$walk = Join-Path $Out 'walk.txt'
$proc = Start-Process -FilePath $Lab -ArgumentList '--size', '1280x720', '--shot', "`"$Out`"", '--walk', "`"$walk`"" -PassThru -Wait
$failures = @()
if ($proc.ExitCode -ne 0) { $failures += "SfxtUiLab exited $($proc.ExitCode) (1 no device, 2 a picture not written, 3 a walk step failed)" }

$lines = if (Test-Path $walk) { @(Get-Content $walk) } else { @() }
$failures += $lines | Where-Object { $_ -notmatch '^PASS ' } | ForEach-Object { "walk: $_" }
$passed = $lines | ForEach-Object { if ($_ -match '^PASS (\S+)') { $Matches[1] } }
$failures += $actions | Where-Object { $_ -notin $passed } | ForEach-Object { "walk: $_ never reached" }

$expected = for ($i = 0; $i -lt $states.Count; $i++) { "$($i + 1)-$($states[$i])-1280x720.png" }
$written = @(Get-ChildItem $Out -Filter *.png | ForEach-Object Name)
$failures += $expected | Where-Object { $_ -notin $written } | ForEach-Object { "shot missing: $_" }
$failures += $written | Where-Object { $_ -notin $expected } | ForEach-Object { "shot not expected: $_" }

if ($failures) {
    $failures | ForEach-Object { Write-Host "FAIL $_" }
    exit 1
}
Write-Host "SfxtUiLabShots: $($lines.Count) walk steps passed, $($written.Count) pictures in $Out"
