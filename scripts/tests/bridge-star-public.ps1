param(
    [ValidateSet('public', 'relay', 'both')]
    [string]$Route = 'both',   # public: relays and hole punching; relay: every packet by an Iroh relay
    [string]$TargetDir = ''    # cargo's target dir; default out\bridge under the checkout (build.ps1's)
)
# The native room over real Iroh (BUILD_PLAN §3 BR2, TEST_PLAN §3.2): a host and three guests of
# sfxt-bridge on this PC, not --local, so the ticket resolves through Iroh discovery, the last
# guest joins by the host's short code, and the traffic goes the way the internet sends it. Each
# member has a fake xlive (rust/sfxt-bridge/tests/common): seats, MEMBER rtt, LINE fan-out, TCP
# through the host, VDP between every pair, a GGPO hop, and the host leaving. Then the legacy forced room's !pair
# test (tests/hub.rs), which needs the internet too.
#   scripts\tests\bridge-star-public.ps1 [-Route public|relay|both] [-TargetDir <dir>]
# Registered as the ctest SfxtBridgeStarPublic (label network: it needs the internet). Exit 77 =
# skipped (no cargo, or no route to Iroh's relays).
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$manifest = Join-Path $root 'rust\sfxt-bridge\Cargo.toml'
if (-not $TargetDir) { $TargetDir = Join-Path $root 'out\bridge' }

$cargo = (Get-Command cargo -ErrorAction SilentlyContinue).Source
if (-not $cargo -and (Test-Path "$env:USERPROFILE\.cargo\bin\cargo.exe")) { $cargo = "$env:USERPROFILE\.cargo\bin\cargo.exe" }
if (-not $cargo) {
    Write-Host 'cargo not found: skipped'
    exit 77
}
# Iroh's default relays answer on HTTPS; without them neither route can work.
try {
    $null = Invoke-WebRequest -Uri 'https://euc1-1.relay.n0.iroh.link/ping' -Method Head -TimeoutSec 10 -UseBasicParsing
} catch {
    if (-not $_.Exception.Response) {
        Write-Host "no route to the Iroh relays ($($_.Exception.Message)): skipped"
        exit 77
    }
}

# The flags build.ps1 and test.ps1 build the bridge with, so the compiled dependencies are reused.
$saved = @{ RUSTFLAGS = $env:RUSTFLAGS; SFXT_TEST_ROUTE = $env:SFXT_TEST_ROUTE; SFXT_BRIDGE_RELAY_ONLY = $env:SFXT_BRIDGE_RELAY_ONLY }
$env:RUSTFLAGS = "--remap-path-prefix=$env:USERPROFILE=~ --remap-path-prefix=$root=."
$failed = @()
try {
    foreach ($r in $(if ($Route -eq 'both') { 'public', 'relay' } else { $Route })) {
        Write-Host "== the star over Iroh, route $r"
        $env:SFXT_TEST_ROUTE = $r
        $env:SFXT_BRIDGE_RELAY_ONLY = if ($r -eq 'relay') { '1' } else { '' }
        & $cargo test --release --manifest-path $manifest --target-dir $TargetDir --test mesh -- `
            --ignored --exact public_star --nocapture
        if ($LASTEXITCODE) { $failed += $r }
    }
    # The legacy forced room (host <udp_port>, join, !pair) stays until package R5.
    Write-Host '== the legacy forced room, !pair'
    $env:SFXT_TEST_ROUTE = ''
    $env:SFXT_BRIDGE_RELAY_ONLY = ''
    & $cargo test --release --manifest-path $manifest --target-dir $TargetDir --test hub -- `
        --ignored --exact legacy_pair_carries_ggpo --nocapture
    if ($LASTEXITCODE) { $failed += 'legacy !pair' }
} finally {
    foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k]) }
}
if ($failed) { throw "over Iroh, failed: $($failed -join ', ')" }
Write-Host 'the star over Iroh passed'
