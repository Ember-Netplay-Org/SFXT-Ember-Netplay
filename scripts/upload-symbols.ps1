param(
    [string]$Zip = '',                          # dist\sfxt-ember-<version>-symbols.zip (scripts\package.ps1); default: the built version's
    [string]$Url = 'https://bugsink.fraccie.be/',
    [string]$Org = 'sfxt',
    [string]$Project = 'sfxt-ember-netplay',   # Bugsink's project slug (its DSN is project 3)
    [string]$EnvFile = '',                      # a .env with SFXT_BUGSINK_TOKEN=..., when the variable is not set
    [string]$SentryCli = '',                    # a sentry-cli to use (tests: a stand-in); default out\tools, fetched once
    [switch]$DryRun                             # check the zip and say what would be uploaded; no token, no upload
)
# Uploads one build's symbols (package CR) to Bugsink, so its minidumps get function names: every binary the package
# ships with its PDB, from the symbols zip scripts\package.ps1 made for that build. Each pair's debug id is checked
# again first (PdbIdentity.psm1: the PE's CodeView GUID and age against the PDB's), and against the zip's manifest; a
# PDB that is not its binary's stops the upload. Bugsink takes them through sentry-cli's debug-files upload (the
# server needs FEATURE_MINIDUMPS on, and (2.6.2) its patched files\views.py: unpatched, it refuses a PDB's
# "<uuid>-<age>" debug ID as "Invalid debug ID"); afterwards each debug id is looked for in sentry-cli's answer.
# The token (a Bugsink auth token that may upload debug files) comes from SFXT_BUGSINK_TOKEN or the .env file, reaches
# sentry-cli in its environment only, and is never printed. CI passes the repository secret SFXT_BUGSINK_TOKEN.
#   scripts\upload-symbols.ps1 [-Zip <symbols zip>] [-EnvFile .env] [-DryRun]
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$build = Join-Path $root 'out'
Import-Module (Join-Path $PSScriptRoot 'PdbIdentity.psm1') -Force

if (-not $Zip) {
    $versionFile = "$build\sfxt\generated\version.txt"
    if (-not (Test-Path $versionFile)) { throw 'build and package first (scripts\build.ps1, scripts\package.ps1), or pass -Zip' }
    $Zip = Join-Path $root "dist\sfxt-ember-$((Get-Content $versionFile -Raw).Trim())-symbols.zip"
}
if (-not (Test-Path -LiteralPath $Zip)) { throw "no symbols zip at $Zip (scripts\package.ps1 makes it)" }

$dir = Join-Path ([IO.Path]::GetTempPath()) "sfxt-symbols-$([Guid]::NewGuid().ToString('N'))"
Expand-Archive -LiteralPath $Zip -DestinationPath $dir
try {
    $manifestPath = Join-Path $dir 'symbols.json'
    if (-not (Test-Path $manifestPath)) { throw "$Zip has no symbols.json: not a symbols zip of this package" }
    $manifest = Get-Content $manifestPath -Raw | ConvertFrom-Json
    $ids = @()
    foreach ($f in $manifest.files) {
        $binary = Join-Path $dir $f.binary
        $pdb = Join-Path $dir $f.pdb
        if (-not (Test-Path -LiteralPath $binary) -or -not (Test-Path -LiteralPath $pdb)) { throw "$Zip lists $($f.binary) and $($f.pdb), which it does not hold" }
        $m = Assert-PdbMatch $binary $pdb
        if ($f.debug_id -and $f.debug_id -ne $m.DebugId) { throw "$($f.binary): the manifest says $($f.debug_id), the files say $($m.DebugId)" }
        $ids += [pscustomobject]@{ Name = $f.binary; DebugId = $m.DebugId }
        Write-Host ("  {0,-28} {1}" -f $f.binary, $m.DebugId)
    }
    if (-not $ids) { throw "$Zip lists no files" }
    Write-Host "$($ids.Count) binaries with their PDBs checked ($($manifest.release))"
    if ($DryRun) {
        Write-Host "dry run: would upload $dir to $Url (org $Org, project $Project)"
        return
    }

    $token = $env:SFXT_BUGSINK_TOKEN
    if (-not $token -and $EnvFile -and (Test-Path $EnvFile)) {
        $line = Get-Content $EnvFile | Where-Object { $_ -match '^\s*SFXT_BUGSINK_TOKEN\s*=' } | Select-Object -First 1
        if ($line) { $token = ($line -replace '^\s*SFXT_BUGSINK_TOKEN\s*=\s*', '' -replace '^["'']|["'']$', '').Trim() }
    }
    if (-not $token) { throw 'no token: set SFXT_BUGSINK_TOKEN or pass -EnvFile' }

    $cli = $SentryCli
    if (-not $cli) {
        $cli = Join-Path $build 'tools\sentry-cli-Windows-x86_64.exe'
        if (-not (Test-Path $cli)) {
            New-Item -ItemType Directory -Force (Split-Path $cli) | Out-Null
            gh release download -R getsentry/sentry-cli --pattern 'sentry-cli-Windows-x86_64.exe' -D (Split-Path $cli) --clobber
            if ($LASTEXITCODE) { throw 'could not fetch sentry-cli (gh release download getsentry/sentry-cli)' }
        }
    }
    $saved = $env:SENTRY_AUTH_TOKEN
    $env:SENTRY_AUTH_TOKEN = $token
    try {
        $global:LASTEXITCODE = 0
        $answer = & $cli --url $Url debug-files upload --org $Org --project $Project --wait $dir 2>&1 | ForEach-Object { "$_" }
        $code = $LASTEXITCODE
    } finally {
        $env:SENTRY_AUTH_TOKEN = $saved
    }
    $answer = @($answer | ForEach-Object { $_.Replace($token, '<token>') })
    $answer | ForEach-Object { Write-Host "  sentry-cli: $_" }
    if ($code) { throw "upload failed (a 404 'Project not found' from Bugsink also means FEATURE_MINIDUMPS is off on the server)" }
    $missing = @($ids | Where-Object { -not ($answer -match [regex]::Escape($_.DebugId)) })
    if ($missing) {
        # sentry-cli lists the files it sent and those the server already had; one not named was not sent.
        Write-Warning "sentry-cli did not name $($missing.Count) of the debug ids: $(($missing | ForEach-Object { "$($_.Name) $($_.DebugId)" }) -join ', ')"
    } else {
        Write-Host "all $($ids.Count) debug ids confirmed by sentry-cli's answer"
    }
} finally {
    Remove-Item -Recurse -Force $dir -ErrorAction SilentlyContinue
}
