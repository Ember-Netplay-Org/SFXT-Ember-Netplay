# SfxtUiLabShots (label ui): SF4 Ember's Online Play UI in SFxT's lab walks the controller walk (--walk, pad and
# keyboard) and then draws every screen (--shot) at 1280x720, then draws every screen again at 1920x1080. SFXT-SHELL:
# SFxT's own screens (--shell sfxt) then draw the same states at both sizes into <Out>\sfxt, with no walk (its steps
# are the sf4 shell's), so the two interfaces compare shot for shot. Passes when the lab exits 0 each time, every walk
# step is PASS (and every step this test names is there), and each shell's pictures are exactly the expected screens
# at both sizes.
#   ui_lab_test.ps1 -Lab <SfxtUiLab.exe> -Out <folder>
param(
    [Parameter(Mandatory)][string]$Lab,
    [Parameter(Mandatory)][string]$Out
)
$ErrorActionPreference = 'Stop'

# The lab's screens, in order (src/sfxt/lab/SfxtUiLab.cxx States).
$states = 'online', 'create', 'create-public', 'join', 'public-rooms', 'room-2', 'room-3-winner-stays', 'room-4-queue',
    'room-4-2v2', 'room-table-options', 'room-3-guest-playing', 'settings', 'settings-room-layout', 'online-no-save', 'join-last-room',
    'settings-input-delay', 'room-delay-row'
# Every step of the controller walk.
$steps = 'pad-online-opens', 'pad-down-join', 'pad-down-public', 'pad-select-public-lists', 'pad-back-online', 'key-up-join',
    'key-enter-join', 'key-escape-online', 'key-up-create', 'pad-select-create', 'pad-create-hosts', 'pad-ready-readies',
    'pad-leave-asks', 'pad-leave-yes', 'pad-leave-leaves', 'pad-back-home', 'pad-home-is-online-and-settings', 'pad-down-settings',
    'pad-select-settings', 'pad-rb-next-tab', 'pad-lb-back-tab', 'pad-down-panel', 'key-escape-home', 'pad-back-closes'
$sizes = '1280x720', '1920x1080'

if (Test-Path $Out) { Remove-Item -Recurse -Force $Out }
New-Item -ItemType Directory -Force $Out | Out-Null
$walk = Join-Path $Out 'walk.txt'
$failures = @()
foreach ($shellKind in 'sf4', 'sfxt') {
    $shots = if ($shellKind -eq 'sf4') { $Out } else { Join-Path $Out 'sfxt' }
    New-Item -ItemType Directory -Force $shots | Out-Null
    foreach ($size in $sizes) {
        $labArgs = @('--size', $size, '--shot', "`"$shots`"", '--shell', $shellKind)
        if ($shellKind -eq 'sf4' -and $size -eq $sizes[0]) { $labArgs += '--walk', "`"$walk`"" }
        $proc = Start-Process -FilePath $Lab -ArgumentList $labArgs -PassThru -Wait
        if ($proc.ExitCode -ne 0) { $failures += "SfxtUiLab ($shellKind shell) at $size exited $($proc.ExitCode) (1 no device, 2 a picture not written, 3 a walk step failed)" }
    }
}

$lines = if (Test-Path $walk) { @(Get-Content $walk) } else { @() }
$failures += $lines | Where-Object { $_ -notmatch '^PASS ' } | ForEach-Object { "walk: $_" }
$passed = $lines | ForEach-Object { if ($_ -match '^PASS (\S+)') { $Matches[1] } }
$failures += $steps | Where-Object { $_ -notin $passed } | ForEach-Object { "walk: $_ never reached" }

$expected = foreach ($size in $sizes) { for ($i = 0; $i -lt $states.Count; $i++) { "$($i + 1)-$($states[$i])-$size.png" } }
$pictures = 0
foreach ($folder in $Out, (Join-Path $Out 'sfxt')) {
    $written = @(Get-ChildItem $folder -Filter *.png | ForEach-Object Name)
    $pictures += $written.Count
    $failures += $expected | Where-Object { $_ -notin $written } | ForEach-Object { "shot missing in ${folder}: $_" }
    $failures += $written | Where-Object { $_ -notin $expected } | ForEach-Object { "shot not expected in ${folder}: $_" }
}

if ($failures) {
    $failures | ForEach-Object { Write-Host "FAIL $_" }
    exit 1
}
Write-Host "SfxtUiLabShots: $($lines.Count) walk steps passed, $pictures pictures in $Out (sf4) and $(Join-Path $Out 'sfxt') (sfxt)"
