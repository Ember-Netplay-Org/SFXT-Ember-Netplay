param(
    [string]$Url = 'https://bugsink.fraccie.be/',
    [string]$Project = 'sfxt-ember-netplay',   # Bugsink's project slug (its DSN is project 3)
    [string]$EnvFile = ''                       # a .env with SFXT_BUGSINK_TOKEN=..., when the variable is not set
)
# Uploads the build's debug files (the sidecar's and the launcher's .pdb) to Bugsink, so crash minidumps get function
# names. Bugsink keeps them by debug ID, one set per build; CI runs this after each nightly and release.
# Bugsink takes them through sentry-cli's debug-files upload; the server needs FEATURE_MINIDUMPS on, and (2.6.2) its
# patched files\views.py: unpatched, it refuses a PDB's "<uuid>-<age>" debug ID as "Invalid debug ID".
# The token (a Bugsink auth token with debug-files:upload) comes from SFXT_BUGSINK_TOKEN or the .env file; it is never
# printed. sentry-cli is fetched into out\tools on first use.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$build = Join-Path $root 'out'
$token = $env:SFXT_BUGSINK_TOKEN
if (-not $token -and $EnvFile -and (Test-Path $EnvFile)) {
    $line = Get-Content $EnvFile | Where-Object { $_ -match '^\s*SFXT_BUGSINK_TOKEN\s*=' } | Select-Object -First 1
    if ($line) { $token = ($line -replace '^\s*SFXT_BUGSINK_TOKEN\s*=\s*', '' -replace '^["'']|["'']$', '').Trim() }
}
if (-not $token) { throw 'no token: set SFXT_BUGSINK_TOKEN or pass -EnvFile' }

$cli = Join-Path $build 'tools\sentry-cli-Windows-x86_64.exe'
if (-not (Test-Path $cli)) {
    New-Item -ItemType Directory -Force (Split-Path $cli) | Out-Null
    Invoke-WebRequest 'https://github.com/getsentry/sentry-cli/releases/download/3.8.2/sentry-cli-Windows-x86_64.exe' -OutFile $cli
}
$files = "$build\sfxt\SfxtSidecar.pdb", "$build\sfxt\SfxtLauncher.pdb"
foreach ($f in $files) { if (-not (Test-Path $f)) { throw 'build first: scripts\build.ps1' } }

$env:SENTRY_AUTH_TOKEN = $token
try {
    & $cli --url $Url debug-files upload --org sfxt --project $Project --wait @files
    if ($LASTEXITCODE) { throw "upload failed (a 404 'Project not found' from Bugsink also means FEATURE_MINIDUMPS is off on the server)" }
} finally {
    $env:SENTRY_AUTH_TOKEN = ''
}
