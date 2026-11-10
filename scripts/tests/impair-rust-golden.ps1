param(
    [string]$OutDir = '',   # where the test binary goes; default out\impair-rust under the checkout
    [switch]$Lint           # also rustfmt --check and clippy (-D warnings) on the file, when they are installed
)
# The Rust half of the I7 impairment model (BUILD_PLAN §2 I7, package IMP): builds rust/sfxt-bridge/src/impair.rs on its
# own with `rustc --edition 2021 --test` (the file is std only, so it needs neither cargo nor the crate's dependencies)
# and runs its tests against tests/data/impair-golden.json, the vector the C++ model (tests/ggpo/impair.hxx) is checked
# against by SfxtImpairGolden. Registered as the ctest SfxtImpairRustGolden (label ggpo); exit 77 = skipped (no rustc).
#   scripts\tests\impair-rust-golden.ps1 [-OutDir <dir>] [-Lint]
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$source = Join-Path $root 'rust\sfxt-bridge\src\impair.rs'
$golden = Join-Path $root 'tests\data\impair-golden.json'
if (-not $OutDir) { $OutDir = Join-Path $root 'out\impair-rust' }

function Find-RustTool([string]$name) {
    $found = (Get-Command $name -ErrorAction SilentlyContinue).Source
    if (-not $found -and (Test-Path "$env:USERPROFILE\.cargo\bin\$name.exe")) { $found = "$env:USERPROFILE\.cargo\bin\$name.exe" }
    $found
}

$rustc = Find-RustTool 'rustc'
if (-not $rustc) {
    Write-Host 'rustc not found: skipped'
    exit 77
}
New-Item -ItemType Directory -Force $OutDir | Out-Null
$exe = Join-Path $OutDir 'impair-test.exe'

& $rustc --edition 2021 --test -O $source -o $exe
if ($LASTEXITCODE) { throw "rustc --test $source failed" }

$previous = $env:SFXT_IMPAIR_GOLDEN
$env:SFXT_IMPAIR_GOLDEN = $golden
try {
    & $exe
    if ($LASTEXITCODE) { throw 'the impair.rs tests failed' }
} finally {
    $env:SFXT_IMPAIR_GOLDEN = $previous
}

if ($Lint) {
    $rustfmt = Find-RustTool 'rustfmt'
    if ($rustfmt) {
        # The crate has no rustfmt.toml: the defaults, as `cargo fmt --check` would apply them.
        & $rustfmt --edition 2021 --check $source
        if ($LASTEXITCODE) { throw "rustfmt --check $source failed" }
    } else { Write-Host 'rustfmt not found: format check skipped' }
    $clippy = Find-RustTool 'clippy-driver'
    if ($clippy) {
        & $clippy --edition 2021 --test $source -o (Join-Path $OutDir 'impair-clippy.exe') -D warnings
        if ($LASTEXITCODE) { throw "clippy on $source failed" }
    } else { Write-Host 'clippy-driver not found: lint skipped' }
}
Write-Host 'impair.rs matches the golden vector'
