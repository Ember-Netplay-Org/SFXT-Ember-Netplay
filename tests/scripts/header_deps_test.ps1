#Requires -Version 7.2
# SfxtScriptsHeaderDeps: scripts/HeaderDeps.ps1 on made-up `ninja -t deps` output, and Repair-HeaderDeps on a made-up
# build tree with a stand-in ninja (a script that prints the tree's deps file and, when asked to build objects, records
# the request and the compiler cache's recache switch, writes the objects and rewrites their deps to this checkout's).
param([Parameter(Mandatory)][string]$Work)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../../scripts/HeaderDeps.ps1')
$failures = 0

function Check([bool]$Ok, [string]$What) {
    if ($Ok) { return }
    $script:failures++
    Write-Host "FAIL: $What"
}

$deps = @(
    'ember/a.cxx.obj: #deps 3, deps mtime 1 (VALID)',
    '    /w/flow/lib/src/session/RoomTypes.hxx',
    '    /w/flow/build/generated/version.hxx',
    '    /t/xwin/crt/include/vector',
    '',
    'ember/b.cxx.obj: #deps 2, deps mtime 1 (VALID)',
    '    /w/flow/lib/src/session/RoomModel.hxx',
    '    /w/other/lib/src/session/RoomTypes.hxx',
    '',
    'ember/c.cxx.obj: #deps 1, deps mtime 1 (STALE)',
    '    /w/flow/lib2/src/x.hxx',
    '',
    'ember/d.cxx.obj: #deps 2, deps mtime 1 (VALID)',
    '    generated/version.hxx',
    '    ../other/lib/src/y.hxx',
    '',
    'ember/e.cxx.obj: #deps 0, deps mtime 1 (VALID)',
    '')
$drive = if ($IsWindows) { 'C:' } else { '' }   # the made-up folders, fully qualified on either system
$deps = $deps -replace '^    /', "    $drive/"
$roots = '/w/flow/sfxt', '/w/flow/lib/', '/w/flow/build', '/t/xwin' | ForEach-Object { "$drive$_" }
$foreign = @(Select-ForeignDepObject $deps "$drive/w/flow/build" $roots)
Check ($foreign -notcontains 'ember/a.cxx.obj') 'headers in the checkouts, the build tree and the toolchain are its own'
Check ($foreign -contains 'ember/b.cxx.obj') "a header in another checkout is foreign (got: $($foreign -join ', '))"
Check ($foreign -contains 'ember/c.cxx.obj') 'a folder whose name starts with a root''s is not that root'
Check ($foreign -contains 'ember/d.cxx.obj') 'a relative header is resolved against the build tree'
Check ($foreign -notcontains 'ember/e.cxx.obj') 'an object without headers is not foreign'
Check ($foreign.Count -eq 3) "each foreign object once (got $($foreign.Count))"
if ($IsWindows) {
    $windowsDeps = 'x.obj: #deps 2, deps mtime 1 (VALID)', '    c:\flow\LIB\src\a.hxx', '    ..\sfxt\src\b.hxx'
    Check (@(Select-ForeignDepObject $windowsDeps 'C:\flow\build' 'C:\flow\sfxt\', 'C:\flow\lib').Count -eq 0) `
        'Windows: backslashes, any case and paths relative to the build tree are the checkouts'' own'
}

# Repair-HeaderDeps: the foreign objects are removed and built again with the caches' recache switch, which is gone after.
$tree = Join-Path $Work 'header-deps'
Remove-Item -Recurse -Force -LiteralPath $tree -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force (Join-Path $tree 'build/ember') | Out-Null
$build = Join-Path $tree 'build'
Set-Content -LiteralPath (Join-Path $build '.ninja_deps') 'stand-in'
foreach ($o in 'a', 'b') { Set-Content -LiteralPath (Join-Path $build "ember/$o.cxx.obj") 'old' }
$own = Join-Path $tree 'lib/x.hxx'
$other = Join-Path $tree 'other/x.hxx'
@('ember/a.cxx.obj: #deps 1, deps mtime 1 (VALID)', "    $own", 'ember/b.cxx.obj: #deps 1, deps mtime 1 (VALID)', "    $other") |
    Set-Content -LiteralPath (Join-Path $build 'deps.txt')
$ninja = Join-Path $tree 'ninja.ps1'
Set-Content -LiteralPath $ninja @'
$C, $Rest = $args[1], @($args | Select-Object -Skip 2)
if ($Rest[0] -eq '-t') { Get-Content -LiteralPath (Join-Path $C 'deps.txt'); exit 0 }
Add-Content -LiteralPath (Join-Path $C 'built.txt') "$($Rest -join ' ') recache=$env:SCCACHE_RECACHE$env:CCACHE_RECACHE"
foreach ($o in $Rest) { Set-Content -LiteralPath (Join-Path $C $o) 'new' }
(Get-Content -LiteralPath (Join-Path $C 'deps.txt')) -replace [regex]::Escape($env:STAND_IN_OTHER), $env:STAND_IN_OWN |
    Set-Content -LiteralPath (Join-Path $C 'deps.txt')
exit 0
'@
$env:STAND_IN_OTHER = $other
$env:STAND_IN_OWN = $own
Repair-HeaderDeps $ninja $build @((Join-Path $tree 'lib'), $build)
$built = @(Get-Content -LiteralPath (Join-Path $build 'built.txt'))
Check ($built.Count -eq 1 -and $built[0] -eq 'ember/b.cxx.obj recache=11') "only the foreign object, past both caches (got: $built)"
Check ((Get-Content -LiteralPath (Join-Path $build 'ember/a.cxx.obj')) -eq 'old') 'an object with its own headers is kept'
Check ((Get-Content -LiteralPath (Join-Path $build 'ember/b.cxx.obj')) -eq 'new') 'the foreign object is compiled again'
Check (!$env:SCCACHE_RECACHE -and !$env:CCACHE_RECACHE) 'the recache switch is off after the repair'
Repair-HeaderDeps $ninja $build @((Join-Path $tree 'lib'), $build)
Check (@(Get-Content -LiteralPath (Join-Path $build 'built.txt')).Count -eq 1) 'a repaired tree builds nothing more'

# A header that is still outside after the fresh compile is one the build really includes: refused.
$env:STAND_IN_OTHER = 'nothing to rewrite'
@('ember/b.cxx.obj: #deps 1, deps mtime 1 (VALID)', "    $other") | Set-Content -LiteralPath (Join-Path $build 'deps.txt')
$refused = $null
try { Repair-HeaderDeps $ninja $build @((Join-Path $tree 'lib'), $build) } catch { $refused = "$_" }
Check ($refused -like '*ember/b.cxx.obj*include headers from outside*') "a real outside header is refused (got: $refused)"
Remove-Item env:STAND_IN_OTHER, env:STAND_IN_OWN
Remove-Item -Recurse -Force -LiteralPath $tree

if ($failures) { Write-Host "$failures check(s) failed"; exit 1 }
Write-Host 'header deps: all checks passed'
