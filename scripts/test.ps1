param(
    [string[]]$Label = @('unit'),   # unit, ggpo, network, script, ui (BUILD_PLAN D16); several: -Label unit,ggpo
    [switch]$Full,                  # the long matrices (SFXT_TEST_FULL=1 for the tests that have one)
    [switch]$NoBridge,              # skip cargo test
    [string]$Vcpkg = $env:VCPKG_ROOT,
    [string]$Config = 'RelWithDebInfo',
    [int]$Jobs = 4
)
# Builds as scripts\build.ps1 does, turns SFxT's tests on (-DSFXT_BUILD_TESTS=ON, Ember's stay off), builds them, and
# runs the labelled ones with ctest, then the bridge's cargo tests. Results go to out\test-results\<stamp>\.
#   scripts\test.ps1 [-Label unit|ggpo|network|script|ui[,...]] [-Full] [-NoBridge] [-Vcpkg <vcpkg root>]
# The game's end-to-end runs are not ctest: they are scripts\e2e\Invoke-E2e.ps1 (D16).
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$build = Join-Path $root 'out'
$known = 'unit', 'ggpo', 'network', 'script', 'ui'
$labels = @($Label | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
foreach ($l in $labels) { if ($l -notin $known) { throw "unknown label '$l' (one of: $($known -join ', '))" } }

# build.ps1 finds the tools, loads the x86 compiler environment into this process and configures out\; the tests reuse
# all of it. Its own targets are built too, so a test run also proves the product still builds.
$buildArgs = @{ Config = $Config }
if ($Vcpkg) { $buildArgs.Vcpkg = $Vcpkg }
& "$PSScriptRoot\build.ps1" @buildArgs
if (-not $?) { throw 'build failed' }

$cache = Get-Content "$build\CMakeCache.txt"
function Get-CacheValue([string]$name) {
    $line = $cache | Where-Object { $_ -match "^$name(:[A-Z]+)?=" } | Select-Object -First 1
    if (-not $line) { throw "$name is not in $build\CMakeCache.txt" }
    $line -replace '^[^=]*=', ''
}
$cmake = Get-CacheValue 'CMAKE_COMMAND'
$ctest = Join-Path (Split-Path $cmake -Parent) 'ctest.exe'

Write-Host '== configure with SFxT tests'
# The cache keeps every other setting build.ps1 gave. SFXT_BUILD_TESTS stays on in the cache afterwards; build.ps1 only
# builds its named targets, so its output does not change.
& $cmake -S "$root\ember" -B $build -DSFXT_BUILD_TESTS=ON
if ($LASTEXITCODE) { throw 'configure with tests failed' }
Write-Host '== SFxT tests'
& $cmake --build $build --target SfxtTests
if ($LASTEXITCODE) { throw 'building the tests failed' }

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$results = Join-Path $build "test-results\$stamp"
New-Item -ItemType Directory -Force $results | Out-Null
$failed = @()

Write-Host "== ctest -L $($labels -join ',')"
$env:SFXT_TEST_FULL = if ($Full) { '1' } else { '' }
$regex = '^(' + ($labels -join '|') + ')$'
& $ctest --test-dir "$build\sfxt" -L $regex --output-on-failure -j $Jobs --no-tests=ignore `
    --output-junit "$results\ctest.xml"
if ($LASTEXITCODE) { $failed += 'ctest' }

if (-not $NoBridge) {
    Write-Host '== cargo test (sfxt-bridge)'
    $cargo = (Get-Command cargo -ErrorAction SilentlyContinue).Source
    if (-not $cargo) { $cargo = "$env:USERPROFILE\.cargo\bin\cargo.exe" }
    # The flags build.ps1 builds the bridge with: the same ones reuse its compiled dependencies instead of rebuilding them.
    $rustFlags = $env:RUSTFLAGS
    $env:RUSTFLAGS = "--remap-path-prefix=$env:USERPROFILE=~ --remap-path-prefix=$root=."
    try {
        & $cargo test --release --manifest-path "$root\rust\sfxt-bridge\Cargo.toml" --target-dir "$build\bridge" 2>&1 |
            Tee-Object -FilePath "$results\cargo-test.log"
        if ($LASTEXITCODE) { $failed += 'cargo test' }
    } finally {
        $env:RUSTFLAGS = $rustFlags
    }
}

if ($failed) { throw "failed: $($failed -join ', ') (logs in $results)" }
Write-Host "tests passed (results in $results)"
