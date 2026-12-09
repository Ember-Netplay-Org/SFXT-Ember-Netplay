# Configures, builds and tests SFxT Ember (x86): the launcher, the sidecar, the command-line patch tool, Ember's xlive.dll
# and the tests, on the Ember library.
#   scripts\build.ps1 -EmberRoot <library checkout> [-Vcpkg <vcpkg root>] [-BuildDir <folder>] [-Config RelWithDebInfo|Debug|Release]
#       [-Target <cmake target>...] [-VersionSuffix -nightly.<date>.<commit>] [-Clean] [-SkipTests] [-KeepGoing] [-NoCompilerCache]
#       [-Lab [-LabAccountService <origin>] [-LabService <origin>]]
#
# -EmberRoot (or SFXT_EMBER_ROOT) names the Ember library checkout (the maintainer's, branch sfxt/lib): the project adds its
# cmake/ember-library, and its vcpkg-overlays give the packages the GGPO patched for Ember and the triplet with the
# wide file names the library's log sinks open.
#
# Windows: Visual Studio 2022 or newer with the C++ workload (CMake and Ninja come with it), vcpkg. The build tree is out\
# unless -BuildDir says otherwise; -VcpkgCache keeps vcpkg's binary cache, buildtrees and downloads on another drive
# (never C: below 100 GB free), and ccache is used when it is on PATH.
#
# Linux build PC (docs/guides/LAPTOP_BUILD.md): the same build is cross-compiled with clang-cl and lld-link against the
# Microsoft CRT and Windows SDK that xwin splats (the library's cmake/cross/clang-cl-x86.cmake; SF4E_XWIN and SF4E_LLVM_BIN
# name them), vcpkg's packages with that toolchain chainloaded into the library's triplet (release packages only, Detours
# from the library's cmake/cross/vcpkg-ports), and the tests through Wine (-TestEmulator or SFXT_TEST_EMULATOR). -BuildDir
# and -VcpkgCache are named there, outside the home folder: the compiled paths would carry its name. Compiles go through
# sccache, which takes SCCACHE_DIR and SCCACHE_SERVER_PORT of this tree's own. A hit from another tree's compile
# replays its /showIncludes; scripts/HeaderDeps.ps1 compiles such objects again before each build.
param(
    [string]$EmberRoot = $env:SFXT_EMBER_ROOT,
    [string]$Vcpkg = $env:VCPKG_ROOT,
    [string]$BuildDir = '',
    [string]$VcpkgCache = $env:SFXT_VCPKG_CACHE,
    [ValidateSet('RelWithDebInfo', 'Debug', 'Release')][string]$Config = 'RelWithDebInfo',
    [string]$VersionSuffix = '',               # a nightly's -nightly.<date>.<commit>; empty for a release
    [string[]]$Target = @(),                   # CMake targets; all of them when empty
    [switch]$Clean,
    [switch]$SkipTests,
    [switch]$KeepGoing,                        # report every failed compile, not the first
    [switch]$NoCompilerCache,                  # compiles go through ccache (Windows) or sccache (Linux) unless this is given
    [switch]$Lab,                              # the in-game lab (SFXT_LAB=ON: synctest, bots, probes); a player build never has it
    [string]$LabAccountService = 'http://127.0.0.1:47924',   # -Lab only: the friends service a lab build names (a local bridge), never SF4 Ember's production one; empty keeps friends on the game's own bridge
    [string]$LabService = '',                  # -Lab only: the game's own service, such as http://127.0.0.1:<port>, for the dev room's public rooms
    [string]$TestEmulator = $env:SFXT_TEST_EMULATOR   # Linux only: the program that runs a Windows test (Wine)
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$triplet = 'x86-windows-wchar-filenames'

# On the Linux build PC the compiled paths (z:/home/<user>/...) go into the binaries: nothing of this build is in the home folder.
function Assert-OutsideHome([string]$path, [string]$what) {
    if ($IsWindows) { return }
    $homeDir = [IO.Path]::GetFullPath($HOME).TrimEnd('/')
    $full = [IO.Path]::GetFullPath($path).TrimEnd('/')
    if ($full -eq $homeDir -or $full.StartsWith("$homeDir/") -or $homeDir.StartsWith("$full/")) {
        throw "$what '$path' is in the home folder, whose name the binaries would carry: use a folder outside it"
    }
}

if (!$EmberRoot -or !(Test-Path (Join-Path $EmberRoot 'cmake/ember-library/CMakeLists.txt'))) {
    throw "Name the Ember library checkout with -EmberRoot or SFXT_EMBER_ROOT (got '$EmberRoot')"
}
$EmberRoot = (Resolve-Path -LiteralPath $EmberRoot).Path
if (!$Vcpkg) {
    foreach ($guess in (Join-Path (Split-Path $root -Parent) 'vcpkg'), (Join-Path $HOME 'vcpkg')) {
        if (Test-Path (Join-Path $guess 'scripts/buildsystems/vcpkg.cmake')) { $Vcpkg = (Resolve-Path $guess).Path; break }
    }
}
if (!$Vcpkg -or !(Test-Path (Join-Path $Vcpkg 'scripts/buildsystems/vcpkg.cmake'))) { throw 'vcpkg not found: pass -Vcpkg or set VCPKG_ROOT' }
if (!$BuildDir) {
    if (!$IsWindows) { throw 'Name the build tree (-BuildDir) on Linux' }
    $BuildDir = Join-Path $root 'out'   # ignored by git (/out*/)
}
$BuildDir = [IO.Path]::GetFullPath($BuildDir)
if (!$IsWindows) {
    if (!$VcpkgCache) { throw 'Name the vcpkg cache folder (-VcpkgCache or SFXT_VCPKG_CACHE) on Linux' }
    foreach ($place in @{ 'This checkout' = $root; '-EmberRoot' = $EmberRoot; '-BuildDir' = $BuildDir; '-VcpkgCache' = $VcpkgCache }.GetEnumerator()) {
        Assert-OutsideHome $place.Value $place.Key
    }
}
if ($Clean -and (Test-Path $BuildDir)) { Move-Item $BuildDir "$BuildDir-old-$(Get-Date -Format yyyyMMddHHmmss)" }

# Tools. Windows: Visual Studio's x86 environment (loaded into this process once: a second vcvarsall on top of the first
# doubles PATH, INCLUDE and LIB, and vcpkg's own vcvarsall in the configure then fails) and the CMake and Ninja that come
# with it or the newest on PATH. Linux: the cross toolchain, with CMake, CTest and Ninja from PATH.
if ($IsWindows) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'Visual Studio with the C++ tools not found' }
    function Find-Tool([string]$name, [string]$inVs) {
        $found = @((Get-Command $name -ErrorAction SilentlyContinue).Source) + @(& $vswhere -all -products * -property installationPath | ForEach-Object { "$_\$inVs" }) |
            Where-Object { $_ -and (Test-Path $_) } | Sort-Object { [version](@(& $_ --version)[0] -replace '^\D*(\d+\.\d+\.\d+).*', '$1') } -Descending | Select-Object -First 1
        if (!$found) { throw "$name not found (install the CMake component of Visual Studio, or put $name on PATH)" }
        $found
    }
    $cmake = Find-Tool cmake 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    $ctest = Join-Path (Split-Path $cmake -Parent) 'ctest.exe'
    $ninja = Find-Tool ninja 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
    if ($env:VSCMD_ARG_TGT_ARCH -ne 'x86' -or "$env:VSINSTALLDIR".TrimEnd('\') -ne $vs.TrimEnd('\')) {
        $environment = & cmd.exe /d /s /c "`"$vs\VC\Auxiliary\Build\vcvarsall.bat`" x86 >nul && set"
        if ($LASTEXITCODE) { throw 'vcvarsall x86 failed' }
        foreach ($line in $environment) { if ($line -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] } }
    }
} else {
    foreach ($name in 'SF4E_XWIN', 'SF4E_LLVM_BIN') {
        if (!(Test-Path -LiteralPath "$([Environment]::GetEnvironmentVariable($name))" -PathType Container)) { throw "$name must name a folder (the xwin splat, the LLVM tools)" }
    }
    foreach ($tool in 'clang-cl', 'lld-link', 'llvm-lib', 'llvm-rc', 'llvm-mt') {
        if (!(Test-Path -LiteralPath (Join-Path $env:SF4E_LLVM_BIN $tool))) { throw "No $tool in SF4E_LLVM_BIN ($env:SF4E_LLVM_BIN)" }
    }
    if (!$TestEmulator -or !(Get-Command $TestEmulator -ErrorAction SilentlyContinue)) { throw "Name the program that runs a Windows test (-TestEmulator or SFXT_TEST_EMULATOR; got '$TestEmulator')" }
    $cmake = (Get-Command cmake -CommandType Application | Select-Object -First 1).Source
    $ctest = (Get-Command ctest -CommandType Application | Select-Object -First 1).Source
    $ninja = (Get-Command ninja -CommandType Application | Select-Object -First 1).Source
}

# What the build is made from, taken before it starts and checked again after its tests (the receipt names these).
. (Join-Path $EmberRoot 'scripts/BuildProvenance.ps1')
$sourceRevision = (& git -C $root rev-parse HEAD)
$sourceFingerprint = Get-SourceFingerprint $root
$emberRevision = (& git -C $EmberRoot rev-parse HEAD)
$emberFingerprint = Get-SourceFingerprint $EmberRoot

# vcpkg keeps its build trees, packages and downloads beside itself and its binary cache under the user profile unless
# told otherwise.
$vcpkgOptions = ''
if ($VcpkgCache) {
    foreach ($folder in 'archives', 'buildtrees', 'packages', 'downloads') { New-Item -ItemType Directory -Force (Join-Path $VcpkgCache $folder) | Out-Null }
    $env:VCPKG_BINARY_SOURCES = "clear;files,$(Join-Path $VcpkgCache 'archives'),readwrite"
    $vcpkgOptions = "--x-buildtrees-root=$(Join-Path $VcpkgCache 'buildtrees');--x-packages-root=$(Join-Path $VcpkgCache 'packages');--downloads-root=$(Join-Path $VcpkgCache 'downloads')"
}

# Compiles go through ccache (Windows) or sccache (Linux), which serves any compile whose inputs it has seen before. It
# cannot cache /Zi, so objects carry their debug information (/Z7); the linker still writes the PDB. Every configure
# states the choice, so a tree never keeps an old one; the receipt records it ("ccache 4.14.1", "sccache 0.19.0").
$compilerCacheName = $null
$ccache = if ($NoCompilerCache) { $null }
    elseif ($IsWindows) { (Get-Command ccache -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source }
    else { (Get-Command sccache -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source }
if ($ccache) {
    $version = [regex]::Match((& $ccache --version | Select-Object -First 1), '\d+(\.\d+)+').Value
    if ($IsWindows) {
        if (!$version -or [version]$version -lt [version]'4.6') { Write-Warning "ccache '$version' is older than 4.6: building without it."; $ccache = $null }
        else { $compilerCacheName = "ccache $version" }
    } else {
        if (!$env:SCCACHE_DIR -or !$env:SCCACHE_SERVER_PORT) { throw 'sccache needs SCCACHE_DIR and SCCACHE_SERVER_PORT here (a cache and a server of this build''s own), or -NoCompilerCache' }
        Assert-OutsideHome $env:SCCACHE_DIR 'SCCACHE_DIR'
        New-Item -ItemType Directory -Force $env:SCCACHE_DIR | Out-Null
        if (!$env:SCCACHE_BASEDIRS) { $env:SCCACHE_BASEDIRS = $BuildDir }
        $compilerCacheName = "sccache $version"
        $env:SF4E_COMPILER_LAUNCHER = $ccache   # vcpkg's port builds (the library's cross toolchain) compile through it too
        & $ccache --zero-stats | Out-Null
    }
}
$compilerCacheOptions = if ($ccache) {
    "-DCMAKE_C_COMPILER_LAUNCHER=$ccache", "-DCMAKE_CXX_COMPILER_LAUNCHER=$ccache", '-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded'
} elseif ($IsWindows) { '-UCMAKE_C_COMPILER_LAUNCHER', '-UCMAKE_CXX_COMPILER_LAUNCHER', '-UCMAKE_MSVC_DEBUG_INFORMATION_FORMAT' }
else { '-UCMAKE_C_COMPILER_LAUNCHER', '-UCMAKE_CXX_COMPILER_LAUNCHER', '-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded' }   # Linux without a cache: the debug information of a cached build all the same
Write-Host "Compiler cache: $(if ($compilerCacheName) { $compilerCacheName } else { 'off' })"

Write-Host "== configure ($Config)"
$configureArgs = @('-S', $root, '-B', $BuildDir, '-G', 'Ninja', "-DCMAKE_MAKE_PROGRAM=$ninja", "-DCMAKE_BUILD_TYPE=$Config",
    "-DCMAKE_TOOLCHAIN_FILE=$(Join-Path $Vcpkg 'scripts/buildsystems/vcpkg.cmake')", "-DVCPKG_TARGET_TRIPLET=$triplet",
    "-DVCPKG_INSTALLED_DIR=$(Join-Path $BuildDir 'vcpkg_installed')", "-DSFXT_EMBER_ROOT=$EmberRoot", "-DSFXT_VERSION_SUFFIX=$VersionSuffix",
    # Every configure states the lab's choice, so a tree never keeps an old one; the receipt records it.
    "-DSFXT_LAB=$(if ($Lab) { 'ON' } else { 'OFF' })",
    # A lab copy's friends go to a local service, never to production; a player build takes the library's default, and
    # states so, so a tree configured as a lab once keeps nothing of it (cmake/sfxt_70_ember_shell.cmake).
    $(if ($Lab) { "-DEMBER_ACCOUNT_SERVICE=$LabAccountService" } else { '-UEMBER_ACCOUNT_SERVICE' }),
    # The dev room's public-room and trust steps run only against a service on this PC (src/ember/DevLoopback.hxx): a lab
    # build that uses them names one with -LabService; otherwise the build's own service stays the default one.
    $(if ($Lab -and $LabService) { "-DEMBER_SERVICE=$LabService" } else { '-UEMBER_SERVICE' }))
if ($vcpkgOptions) { $configureArgs += "-DVCPKG_INSTALL_OPTIONS=$vcpkgOptions" }
if ($IsWindows) {
    # The library's triplet reads the environment loaded above; the library's overlay port carries the patched GGPO.
    $configureArgs += "-DVCPKG_OVERLAY_PORTS=$(Join-Path $EmberRoot 'vcpkg-overlays/ports')", "-DVCPKG_OVERLAY_TRIPLETS=$(Join-Path $EmberRoot 'vcpkg-overlays/triplets')"
} else {
    # Import libraries are found case-insensitively on Windows; the splat has them in lower case. Every name the two
    # checkouts spell otherwise (Bcrypt, AdvApi32, ...) gets a link in the splat.
    foreach ($source in $root, $EmberRoot) {
        & python3 -I (Join-Path $EmberRoot 'cmake/cross/case-links.py') $source $env:SF4E_XWIN
        if ($LASTEXITCODE) { throw "case-links.py failed ($LASTEXITCODE)" }
    }
    # The library's triplet with the cross toolchain chainloaded into every port build, release packages only (what this
    # build links); vcpkg's own tools are built for Linux (host triplet x64-linux).
    $triplets = Join-Path $BuildDir 'cross-triplets'
    New-Item -ItemType Directory -Force $triplets | Out-Null
    $tripletText = ([IO.File]::ReadAllText((Join-Path $EmberRoot "vcpkg-overlays/triplets/$triplet.cmake"))).Replace("`r`n", "`n")
    $tripletText += "`n# scripts/build.ps1 on Linux: clang-cl (the library's cmake/cross/clang-cl-x86.cmake); release packages only.`nset(VCPKG_CHAINLOAD_TOOLCHAIN_FILE `"$(Join-Path $EmberRoot 'cmake/cross/clang-cl-x86.cmake')`")`nset(VCPKG_LOAD_VCVARS_ENV OFF)`nset(VCPKG_BUILD_TYPE release)`nset(VCPKG_ENV_PASSTHROUGH SF4E_XWIN SF4E_LLVM_BIN)`n# The compiler cache: where it is, not what a package is built from.`nset(VCPKG_ENV_PASSTHROUGH_UNTRACKED SF4E_COMPILER_LAUNCHER SCCACHE_DIR SCCACHE_SERVER_PORT SCCACHE_BASEDIRS)`n"
    $tripletPath = Join-Path $triplets "$triplet.cmake"
    # Rewritten only when it changes: vcpkg hashes the triplet into every package's ABI.
    if (!(Test-Path -LiteralPath $tripletPath) -or [IO.File]::ReadAllText($tripletPath) -cne $tripletText) { [IO.File]::WriteAllText($tripletPath, $tripletText) }
    # Detours's own port builds with nmake, on Windows only: the library's cmake/cross/vcpkg-ports has it built with CMake.
    $overlayPorts = @((Join-Path $EmberRoot 'vcpkg-overlays/ports'), (Join-Path $EmberRoot 'cmake/cross/vcpkg-ports')) -join ';'
    $configureArgs += "-DVCPKG_CHAINLOAD_TOOLCHAIN_FILE=$(Join-Path $EmberRoot 'cmake/cross/clang-cl-x86.cmake')", '-DVCPKG_HOST_TRIPLET=x64-linux',
        "-DVCPKG_OVERLAY_PORTS=$overlayPorts", "-DVCPKG_OVERLAY_TRIPLETS=$triplets", '-DVCPKG_APPLOCAL_DEPS=OFF',
        "-DCMAKE_CROSSCOMPILING_EMULATOR=$((Get-Command $TestEmulator).Source)"
}
& $cmake @configureArgs @compilerCacheOptions
if ($LASTEXITCODE) { throw "configure failed ($LASTEXITCODE)" }

# Objects whose recorded headers a compiler cache hit took from another checkout or build tree are compiled again first
# (scripts/HeaderDeps.ps1). Headers come from the two checkouts, the build tree and the toolchain.
. (Join-Path $PSScriptRoot 'HeaderDeps.ps1')
$headerRoots = @($root, $EmberRoot, $BuildDir) + $(if ($IsWindows) { $env:INCLUDE -split ';' | Where-Object { $_ } }
    else { $env:SF4E_XWIN, (Split-Path $env:SF4E_LLVM_BIN -Parent) })
Repair-HeaderDeps $ninja $BuildDir $headerRoots

Write-Host "== build $(if ($Target) { $Target -join ' ' } else { '(all targets)' })"
& $cmake --build $BuildDir $(if ($Target) { '--target'; $Target }) $(if ($KeepGoing) { '--'; '-k'; '0' })
if ($LASTEXITCODE) { throw "build failed ($LASTEXITCODE)" }
if (!$SkipTests) {
    Write-Host '== tests'
    & $ctest --test-dir $BuildDir --output-on-failure -j $(if ($env:SFXT_TEST_JOBS) { $env:SFXT_TEST_JOBS } else { 4 })
    if ($LASTEXITCODE) { throw "tests failed ($LASTEXITCODE)" }
}
if ($ccache -and !$IsWindows) {
    Write-Output '== sccache statistics'
    & $ccache --show-stats
}
if ($sourceRevision -ne (& git -C $root rev-parse HEAD) -or $sourceFingerprint -ne (Get-SourceFingerprint $root)) {
    throw 'SFxT Ember source changed while it was being built; no receipt is made for a tree the binaries were not built from. Build again.'
}
if ($emberRevision -ne (& git -C $EmberRoot rev-parse HEAD) -or $emberFingerprint -ne (Get-SourceFingerprint $EmberRoot)) {
    throw 'The Ember library source changed while SFxT Ember was being built; no receipt is made. Build again.'
}

# The build's receipt (build-provenance.json in the build tree): both checkouts that made it, at which commits and with
# which source fingerprints (the library's Get-SourceFingerprint: every tracked and untracked file's hash), the binaries
# it made, the toolchain and whether its tests passed. A build without its tests is marked so.
$toolchain = if ($IsWindows) {
    [ordered]@{ host = 'windows'; compiler = "MSVC $env:VCToolsVersion"; sdk = "Windows SDK $($env:WindowsSDKVersion.TrimEnd('\'))" }
} else {
    [ordered]@{ host = 'linux'; compiler = "$(& (Join-Path $env:SF4E_LLVM_BIN 'clang-cl') --version | Select-Object -First 1)".Trim()
        linker = "$(& (Join-Path $env:SF4E_LLVM_BIN 'lld-link') --version | Select-Object -First 1)".Trim()
        splat = "xwin $((Get-Content -LiteralPath (Join-Path $env:SF4E_XWIN '.xwin-version') -Raw).Trim())" }
}
$binaryNames = @('sfxt/SfxtLauncher.exe', 'sfxt/SfxtSidecar.dll', 'sfxt/SfxtPatch.exe', 'sfxt/xlive.dll', 'sfxt/Updater.exe', 'sfxt_package_check.exe')
$receipt = [ordered]@{
    schema = 1
    product = 'SFxT Ember'
    version = (Get-Content -LiteralPath (Join-Path $BuildDir 'generated/version.txt') -Raw).Trim()
    sourceRoot = $root
    sourceRevision = $sourceRevision
    sourceFingerprint = $sourceFingerprint
    emberRoot = $EmberRoot
    emberRevision = $emberRevision
    emberFingerprint = $emberFingerprint
    buildRoot = $BuildDir
    config = $Config
    targets = @($Target)
    lab = [bool]$Lab
    testsPassed = !$SkipTests
    compilerCache = $compilerCacheName
    toolchain = $toolchain
    binaries = @(foreach ($name in $binaryNames) {
        $path = Join-Path $BuildDir $name
        if (Test-Path -LiteralPath $path) { [ordered]@{ path = $name; sha256 = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash } }
    })
    builtAt = (Get-Date).ToUniversalTime().ToString('o')
}
$receipt | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $BuildDir 'build-provenance.json') -Encoding UTF8
Write-Output "build receipt: $(Join-Path $BuildDir 'build-provenance.json') (tests $(if ($SkipTests) { 'skipped' } else { 'passed' }))"
