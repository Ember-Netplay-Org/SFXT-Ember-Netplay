param([Parameter(Mandatory)][string]$Build)   # the build folder (out)
# SfxtPdbIdentity (package CR): scripts\PdbIdentity.psm1 pairs each built binary with its own PDB and refuses another's;
# scripts\upload-symbols.ps1 checks a symbols zip's pairs and hands the folder to sentry-cli with the token in its
# environment only (a stand-in sentry-cli here: no network, no token printed).
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
Import-Module "$root\scripts\PdbIdentity.psm1" -Force
$failed = 0
function Check([string]$what, [scriptblock]$test) {
    try { & $test; "PASS $what" } catch { "FAIL ${what}: $_"; $script:failed++ }
}

$pairs = @(
    @("$Build\sfxt\SfxtSidecar.dll", 'SfxtSidecar.pdb'),
    @("$Build\sfxt\xlive.dll", 'xlive.pdb'),
    @("$Build\sfxt\SfxtLauncher.exe", 'SfxtLauncher.pdb'),
    @("$Build\bridge\release\sfxt-bridge.exe", 'sfxt_bridge.pdb'))
foreach ($p in $pairs) {
    if (-not (Test-Path $p[0])) { "SKIP $($p[0]): not built"; continue }
    Check "$(Split-Path $p[0] -Leaf) names $($p[1]) and matches it" {
        $pe = Get-PeDebugInfo $p[0]
        if ($pe.PdbName -ne $p[1]) { throw "names $($pe.PdbName)" }
        if ($pe.DebugId -notmatch '^[0-9a-f]{8}-([0-9a-f]{4}-){3}[0-9a-f]{12}-[0-9a-f]+$') { throw "debug id $($pe.DebugId)" }
        $pdb = Find-Pdb $p[0]
        if (-not $pdb) { throw 'no PDB beside it' }
        $m = Assert-PdbMatch $p[0] $pdb
        if ($m.DebugId -ne $pe.DebugId) { throw 'debug ids differ' }
    }
}
Check "another binary's PDB is refused" {
    $refused = $false
    try { Assert-PdbMatch "$Build\sfxt\SfxtSidecar.dll" "$Build\sfxt\xlive.pdb" | Out-Null } catch { $refused = $_ -match 'is not' }
    if (-not $refused) { throw 'accepted' }
}
$scratch = Join-Path ([IO.Path]::GetTempPath()) "sfxt-pdb-identity-$PID"
New-Item -ItemType Directory -Force $scratch | Out-Null
try {
    Check 'a file that is no PE or no PDB is refused' {
        Set-Content "$scratch\not.dll" 'MZ but nothing else'
        Set-Content "$scratch\not.pdb" 'not an MSF file at all, long enough to be read as a header 0123456789'
        foreach ($f in "$scratch\not.dll") { $r = $false; try { Get-PeDebugInfo $f | Out-Null } catch { $r = $true }; if (-not $r) { throw "$f accepted" } }
        $r = $false; try { Get-PdbDebugInfo "$scratch\not.pdb" | Out-Null } catch { $r = $true }; if (-not $r) { throw 'pdb accepted' }
    }

    # upload-symbols.ps1 on a zip of the sidecar's pair, with a stand-in sentry-cli.
    Check 'upload-symbols checks the zip and runs sentry-cli with the token in its environment' {
        $zipDir = "$scratch\zip"
        New-Item -ItemType Directory -Force $zipDir | Out-Null
        Copy-Item "$Build\sfxt\SfxtSidecar.dll", "$Build\sfxt\SfxtSidecar.pdb" $zipDir
        $m = Assert-PdbMatch "$zipDir\SfxtSidecar.dll" "$zipDir\SfxtSidecar.pdb"
        @{ release = 'sfxt-ember@test'; files = @(@{ binary = 'SfxtSidecar.dll'; pdb = 'SfxtSidecar.pdb'; debug_id = $m.DebugId; code_id = $m.CodeId }) } |
            ConvertTo-Json -Depth 4 | Set-Content "$zipDir\symbols.json"
        Compress-Archive "$zipDir\*" "$scratch\symbols.zip" -Force
        $calls = "$scratch\calls.txt"
        Set-Content "$scratch\fake-cli.ps1" @"
`$token = if (`$env:SENTRY_AUTH_TOKEN -eq 'secret-token-value') { 'token-set' } else { 'no-token' }
Add-Content '$calls' ("`$token " + (`$args -join ' '))
'Uploaded 1 debug file'
'  $($m.DebugId) (SfxtSidecar.pdb; x86 debug companion)'
"@
        $env:SFXT_BUGSINK_TOKEN = 'secret-token-value'
        try {
            $out = & "$root\scripts\upload-symbols.ps1" -Zip "$scratch\symbols.zip" -SentryCli "$scratch\fake-cli.ps1" 6>&1 2>&1 | Out-String
        } finally { $env:SFXT_BUGSINK_TOKEN = '' }
        if ($out -match 'secret-token-value') { throw 'the token was printed' }
        $call = Get-Content $calls -Raw
        if ($call -notmatch '^token-set ' -or $call -notmatch 'debug-files upload' -or $call -notmatch '--project sfxt-ember-netplay') { throw "sentry-cli got: $call" }
        if ($out -notmatch 'confirmed') { throw "no confirmation in: $out" }
    }
    Check 'upload-symbols refuses a zip whose PDB is not its binary''s' {
        $bad = "$scratch\bad"
        New-Item -ItemType Directory -Force $bad | Out-Null
        Copy-Item "$Build\sfxt\SfxtSidecar.dll" $bad
        Copy-Item "$Build\sfxt\xlive.pdb" "$bad\SfxtSidecar.pdb"
        @{ release = 'x'; files = @(@{ binary = 'SfxtSidecar.dll'; pdb = 'SfxtSidecar.pdb'; debug_id = 'x'; code_id = 'x' }) } | ConvertTo-Json -Depth 4 | Set-Content "$bad\symbols.json"
        Compress-Archive "$bad\*" "$scratch\bad.zip" -Force
        $refused = $false
        $env:SFXT_BUGSINK_TOKEN = 'secret-token-value'
        try { & "$root\scripts\upload-symbols.ps1" -Zip "$scratch\bad.zip" -SentryCli "$scratch\fake-cli.ps1" *> $null } catch { $refused = "$_" -match 'is not' } finally { $env:SFXT_BUGSINK_TOKEN = '' }
        if (-not $refused) { throw 'uploaded' }
    }
} finally {
    Remove-Item -Recurse -Force $scratch -ErrorAction SilentlyContinue
}
if ($failed) { throw "$failed checks failed" }
'all checks passed'
