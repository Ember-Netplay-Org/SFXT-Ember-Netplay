param(
    [Parameter(Mandatory)] [string]$Exe,          # SfxtGgpoMeshTest.exe
    [string]$Out = 'matrix-results.json',
    # Lists as arrays or comma-separated strings (pwsh -File passes '2,4' as one string).
    [string[]]$Players = @(2, 3, 4),
    [string[]]$OneWay = @(0, 50, 100, 150, 250),  # ms per direction (TEST_PLAN §4.2)
    [string[]]$Jitter = @(0, 10, 30),
    [string[]]$Loss = @(0, 1, 3, 5),              # percent
    [int]$Frames = 600,
    [int]$Seed = 1,
    [switch]$Force                                # run without SFXT_TEST_FULL=1
)
# The GGPO mesh matrix of TEST_PLAN §4.2 (BUILD_PLAN GG1, scripts\test.ps1 -Full): every (one-way, jitter, loss) cell for
# every player count, one SfxtGgpoMeshTest run each with the sidecar's Auto delay (--delay auto, PL's DelayChoice), so the
# high rows run at the delay a real match would pick and the exe expects held frames where its bound says so. Each run's
# JSON line goes into $Out with the cell, and the script fails if any cell failed.
#   ggpo-matrix.ps1 -Exe <SfxtGgpoMeshTest.exe> [-Out matrix-results.json] [-Players 2,3,4] [-Force]
# As a ctest (SfxtGgpoMatrix) it exits 77, skipped, unless SFXT_TEST_FULL=1: 180 runs of 600 frames take about 40 min.
$ErrorActionPreference = 'Stop'
if (-not $Force -and $env:SFXT_TEST_FULL -ne '1') {
    Write-Host 'ggpo-matrix: skipped (set SFXT_TEST_FULL=1, scripts\test.ps1 -Full, or pass -Force)'
    exit 77
}
if (-not (Test-Path $Exe)) { throw "no mesh test at $Exe" }
function ConvertTo-IntList([string[]]$list) { @($list | ForEach-Object { $_ -split ',' } | Where-Object { $_ } | ForEach-Object { [int]$_ }) }
$Players = ConvertTo-IntList $Players
$OneWay = ConvertTo-IntList $OneWay
$Jitter = ConvertTo-IntList $Jitter
$Loss = ConvertTo-IntList $Loss
$outDir = Split-Path -Parent ([IO.Path]::GetFullPath($Out))
New-Item -ItemType Directory -Force $outDir | Out-Null
$cellJson = Join-Path $outDir 'cell.json'

$cells = foreach ($n in $Players) { foreach ($ow in $OneWay) { foreach ($j in $Jitter) { foreach ($l in $Loss) {
    [pscustomobject]@{ players = $n; one_way_ms = $ow; jitter_ms = $j; loss_pct = $l }
} } } }
$results = [Collections.Generic.List[object]]::new()
$failed = 0
$i = 0
foreach ($cell in $cells) {
    $i++
    $cellArgs = @('--players', $cell.players, '--default-link', "$($cell.one_way_ms),$($cell.jitter_ms),$($cell.loss_pct)",
        '--delay', 'auto', '--frames', $Frames, '--seed', $Seed, '--json', $cellJson)
    Remove-Item -LiteralPath $cellJson -ErrorAction SilentlyContinue
    $started = Get-Date
    $stderr = & $Exe @cellArgs 2>&1 | Where-Object { $_ -is [Management.Automation.ErrorRecord] } | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
    $run = if (Test-Path $cellJson) { Get-Content -Raw $cellJson | ConvertFrom-Json } else { $null }
    $ok = $code -eq 0 -and $run -and $run.passed
    if (-not $ok) { $failed++ }
    $results.Add([pscustomobject]@{
        cell = $cell; args = $cellArgs -join ' '; exit_code = $code; passed = [bool]$ok
        seconds = [math]::Round(((Get-Date) - $started).TotalSeconds, 1); errors = @($stderr); run = $run
    })
    $verdict = if ($ok) { 'ok' } else { 'FAILED' }
    Write-Host ("[{0}/{1}] N={2} {3},{4},{5}% delay {6}: {7}" -f $i, @($cells).Count, $cell.players, $cell.one_way_ms,
        $cell.jitter_ms, $cell.loss_pct, $(if ($run) { $run.delays -join ',' } else { '?' }), $verdict)
    foreach ($line in $stderr) { Write-Host "    $line" }
}
Remove-Item -LiteralPath $cellJson -ErrorAction SilentlyContinue
[pscustomobject]@{
    generated = (Get-Date).ToString('o'); exe = (Resolve-Path $Exe).Path; frames = $Frames; seed = $Seed
    cells = $results.Count; failed = $failed; results = $results
} | ConvertTo-Json -Depth 8 | Set-Content -Encoding utf8 $Out
Write-Host "ggpo-matrix: $($results.Count - $failed)/$($results.Count) cells passed ($Out)"
if ($failed) { exit 1 }
exit 0
